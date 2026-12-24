// The pump on two cores — see pump_split.h for the design and the three consequences of
// executing in stream order. This file is the stream, the D thread and the run-ahead
// table; pm4.cpp is where the walk decides between executing and appending.
//
// ONE STREAM, NOT TWO. The first build carried the register runs and the stores in a
// log and the draws / swaps / interrupts in a separate op ring, each op naming the log
// position it had to be replayed to. That is two orders, and the seam between them was
// a real defect: D's idle path replayed the log "as far as W has published", which
// could be PAST an op W had just queued — a scratch-mirror poison store landed before
// the INTERRUPT op it followed in the stream, and the guest ISR called 0x0BADF00D
// (crowd run split4w, `ctr=0BADF00D`, exactly the crash the pre-phase-C guard existed
// for). Everything is one record stream now: a run, a store, a draw, a swap, an
// interrupt, a shader bind, each a header dword and a payload, consumed in order. There
// is no second position to disagree with.
#include "pump_split.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

#if !defined(_WIN32)
#include <pthread.h>
#include <time.h>
#endif
#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#endif
#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#define SPLIT_PAUSE() _mm_pause()
#else
#define SPLIT_PAUSE() ((void)0)
#endif

#include "../cpu/fence_wait.h"
#include "../cpu/speedrun_block.h"
#include "../cpu/thread_budget.h"
#include "../cpu/thread_counters.h"
#include "../cpu/timebase.h"
#include "../host/window.h"
#include "pm4.h"
#include "vk_renderer.h"

namespace split {

bool g_on = false;

namespace {

// --- the stream ----------------------------------------------------------------------
// 32 MB of dwords: ~1.2 M a crowd frame (815 k of register runs, 11 k stores, 8.7 k
// draws at 29 dwords). W blocks when it is full, and a blocked W delays the vblank ISR it
// also delivers — but the guest cannot run more than ~2 frames ahead of the fences D
// writes, so ~7 frames of capacity means "never"; `wSpaceWaits` says whether that held.
// CZ_PUMP_SPLIT_MB=N (a power of two, 2..64) sizes the ring — the arm for "does a ring
// that cycles fresh lines through L3 every frame cost the guest its +0.4 ms" (§2 of the
// kickoff): a 4 MB ring wraps every ~1.1 crowd frames and stays L3-resident.
uint32_t kLogDwords = 1u << 23;
uint32_t kLogMask = kLogDwords - 1;

// Record headers. A register run is `(index << 16) | count` with index < 0x8000; every
// other kind has a top halfword no register index can reach.
constexpr uint32_t kSkip = 0xFFFF0000u;       // the rest of this lap is unused
constexpr uint32_t kStore = 0xFFFE0002u;      // va, value
constexpr uint32_t kIrq = 0xFFFC0000u;        // (no payload)
constexpr uint32_t kSwap = 0xFFFB0003u;       // front, w, h
constexpr uint32_t kShader = 0xFFFA0006u;     // type, sizeDwords, hash lo/hi, ptr lo/hi
constexpr uint32_t kTileClear = 0xFFF90003u;  // copy control, colour clear, depth clear
constexpr uint32_t kDrawKind = 0xFFFDu;       // low halfword = payload dwords

struct DrawRec
{
    Pm4Draw d;
    Pm4ShaderBinding vs, ps;
    DrawCtx ctx;
};
constexpr uint32_t kDrawDwords = uint32_t(sizeof(DrawRec) / 4);
static_assert(sizeof(DrawRec) % 4 == 0, "DrawRec must be whole dwords");
static_assert(kDrawDwords < 0x10000, "DrawRec header halfword");

uint32_t* g_log = nullptr;
uint8_t* g_base = nullptr;
void (*g_deliver)() = nullptr;

// Each group below has ONE writing thread and starts its own pair of cache lines, so a
// thread's private bookkeeping never shares a line with a word the other one polls.
alignas(128) uint64_t g_head = 0;           // W-private write position
uint64_t g_tailSeen = 0;                   // W-private: the last g_tail it loaded
// The trailing register run, if the last record is one and it is unpublished: a run
// contiguous with it is appended to it rather than started as a new record. The guest
// writes its constants in many adjacent runs (part 109's census: 64.6% of runs are 1-7
// dwords), and every record costs D a dependent header load.
uint64_t g_lastRunHdr = ~0ull;
uint32_t g_lastRunEnd = 0;                 // index just past the trailing run
alignas(128) std::atomic<uint64_t> g_pub{ 0 };          // W -> D: records complete up to here
alignas(128) std::atomic<uint64_t> g_tail{ 0 };         // D -> W: consumed up to here
alignas(128) uint64_t g_tailLocal = 0;      // D-private

// The interrupt hand-off (design point 2).
alignas(128) std::atomic<uint64_t> g_irqRequested{ 0 };
std::atomic<uint64_t> g_irqDelivered{ 0 };

// D's park when the stream is empty (menus, loads, a guest waiting on us).
alignas(128) std::mutex g_parkMx;
std::condition_variable g_parkCv;
std::atomic<bool> g_dSleeping{ false };
// W's nap between ticks, made interruptible so an interrupt request from D does not
// wait out the whole tick (100 us a request, 3.3 a frame, before this existed).
std::mutex g_napMx;
std::condition_variable g_napCv;
std::atomic<bool> g_wNapping{ false };

// CZ_PUMP_WAKE=1: W stops sleeping through the two things a dry `cz-draw` waits for.
//   * the guest's ring kick ends the nap (NoteKick). Without it a kick that lands during a
//     nap waits the nap out, and on Windows a nap is 1-2 ms whatever was asked for;
//   * held at a WAIT_REG_MEM that only the title's vblank ISR releases (the swap queue's
//     [mirror+4], once a frame), W waits for exactly the next vblank, which W itself
//     delivers. Windows only: elsewhere the nap ladder is fine enough.
// =2 is the kick half alone. Both counts stay 0 with the arm off, so the nap's predicate is
// then the old one.
std::atomic<uint64_t> g_kicks{ 0 };       // guest threads: kicks so far
std::atomic<uint64_t> g_kickWakes{ 0 };   // ...of which found W napping
uint64_t g_kicksSeen = 0;                 // W: kicks up to its last nap

// CZ_PUMP_NAP_CENSUS=1: what W's naps wait for and what ends them, every 5 s. W-private.
// Rows: the ring was drained / held at a WAIT_REG_MEM whose word has one of our own stores
// still queued / held on any other word. `landed` = that store landed during the nap, so a
// wake from D at the store would have ended it. `dry` = the part of the naps with D out of
// work at the end of them: the only part that costs the frame anything.
uint32_t g_heldVa = 0;                    // the word of the last unmet wait since the last nap
uint64_t g_heldPos = 0;                   // our queued store to it (0 = none)
std::atomic<uint64_t> g_dIdleSince{ 0 };  // D: when it ran dry (0 = busy), for the census
// =N (N >= 16) alternates in one process: N swaps on, N off, on in the even blocks. Two runs
// minutes apart are not comparable on a laptop whose clock drifts; neighbouring blocks are.
extern Stats g_stats;
int WakeArm()
{
    static const int arm = [] {
        const char* e = getenv("CZ_PUMP_WAKE");
        // ON BY DEFAULT ON WINDOWS since 2026-12-21, the user's call; =0 is the control.
        // Off elsewhere: the vblank half is Windows-only, and the kick half alone was a null.
#if defined(_WIN32)
        constexpr int kDefault = 1;
#else
        constexpr int kDefault = 0;
#endif
        const int v = e && *e ? atoi(e) : kDefault;
        if (v == 0 && kDefault)
            fprintf(stderr, "[split] CZ_PUMP_WAKE=0 — the walk naps by the clock (the control)\n");
        if (v >= 16)
            fprintf(stderr, "[split] CZ_PUMP_WAKE=%d — ALTERNATING: %d swaps on, %d off\n", v, v, v);
        else if (v)
            fprintf(stderr, "[split] CZ_PUMP_WAKE=%d — a ring kick ends the walk's nap%s\n", v,
                    v == 1 ? ", and a frame held for the vblank is released on time" : "");
        return v;
    }();
    if (arm < 16)
        return arm;
    return (g_stats.swaps / uint64_t(arm)) & 1 ? 0 : 1;
}

// D's replica register file. 0x8000 dwords — pm4's kRegCount, restated here because the
// two must agree and pm4.cpp's is file-local; a run header's index cannot exceed it.
constexpr uint32_t kRegCount = 0x8000;
alignas(64) uint32_t g_regsD[kRegCount];

const DrawCtx* g_cur = nullptr;
// D: the kind of the last record consumed (for attributing idle time — what did D run
// dry AFTER: a swap, an interrupt, a store, a draw?). Index by g_lastKind: 0 run/other,
// 1 draw, 2 store, 3 irq, 4 swap.
uint32_t g_lastKind = 0;
// The palette accumulator (see TakePalette).
uint32_t g_palCover = 0, g_palPartial = 0, g_palCoverBursts = 0, g_palPartialBursts = 0;
uint32_t g_palHigh = 0;

Stats g_stats{};
// The walk thread's CPU clock, read from the renderer's [fps] line on another thread.
// Each platform spells "another thread's CPU time" differently, so the walk thread
// captures its own handle at Start: a clock id on Linux, a real thread handle on Windows
// (GetCurrentThread() is a pseudo-handle that means "the caller", useless to a reader on
// another thread), a Mach port on macOS. Same sources as GuestThread::CpuSecondsOf, so the
// `walk cpu` and `guest main/draw` columns are comparable. Until 2026-12-21 only Linux had
// one, and the column read -1 on Windows and macOS.
#if defined(__linux__)
clockid_t g_wClock;
bool g_haveWClock = false;
#elif defined(_WIN32)
HANDLE g_wThread = nullptr;
bool g_haveWClock = false;
#elif defined(__APPLE__)
mach_port_t g_wMachThread = MACH_PORT_NULL;
bool g_haveWClock = false;
#endif

// W: the stream position just past the last deferred store to each of the words the
// walk's WAIT_REG_MEMs poll (a handful of addresses in the device's writeback block),
// and the value it carries. A wait that is unmet while D has not reached that position
// is a wait on OUR OWN store — see PendingStoreValue.
constexpr uint32_t kStoreTrack = 64;
struct StoreTrack { uint32_t va; uint32_t value; uint64_t pos; };
StoreTrack g_storeTrack[kStoreTrack];
uint32_t g_storeTrackN = 0;

inline uint64_t NowNs()
{
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count());
}

inline void GuestStore32(uint8_t* base, uint32_t va, uint32_t value)
{
    const uint32_t raw = __builtin_bswap32(value);
    memcpy(base + va, &raw, 4);
}

inline void WakeD()
{
    if (g_dSleeping.load(std::memory_order_seq_cst))
    {
        std::lock_guard<std::mutex> lk(g_parkMx);
        g_parkCv.notify_one();
    }
}

// W: reserve `need` dwords that do not straddle the physical end (padding the lap out
// with a skip record if they would), waiting for D to free space if it must. Services
// the interrupt hand-off while it waits so D can never be waiting on W while W waits
// on D.
inline uint32_t* Reserve(uint64_t need)
{
    const uint32_t off = uint32_t(g_head & kLogMask);
    const uint64_t pad = (off + need > kLogDwords) ? (kLogDwords - off) : 0;
    for (;;)
    {
        // The last tail seen is only ever too OLD, which understates the free space: load
        // the shared word again only when it says the ring is full.
        if (g_head + pad + need - g_tailSeen <= kLogDwords)
            break;
        g_tailSeen = g_tail.load(std::memory_order_acquire);
        if (g_head + pad + need - g_tailSeen <= kLogDwords)
            break;
        ++g_stats.wSpaceWaits;
        ServiceInterrupts();
        std::this_thread::yield();
    }
    if (pad)
    {
        g_log[off] = kSkip;
        g_head += pad;
    }
    return g_log + (g_head & kLogMask);
}

void NapCensus(uint64_t ns, bool byIrq, bool byKick)
{
    static const bool on = getenv("CZ_PUMP_NAP_CENSUS") != nullptr;
    if (!on)
        return;
    struct Row { uint64_t n[3], ns[3], landed, landedNs, dryNs, dry; uint32_t va, val; };   // cause: clock, irq, kick
    static Row rows[3] = {};
    static uint64_t t0 = NowNs(), swaps0 = 0;
    const int r = !g_heldVa ? 0 : g_heldPos ? 1 : 2, c = byIrq ? 1 : byKick ? 2 : 0;
    ++rows[r].n[c];
    rows[r].ns[c] += ns;
    const uint64_t end = NowNs();
    if (const uint64_t since = g_dIdleSince.load(std::memory_order_acquire))
    {
        ++rows[r].dry;
        rows[r].dryNs += end > since ? std::min(ns, end - since) : 0;
    }
    if (r == 2 && c == 0)
    {
        rows[r].va = g_heldVa;            // the last one, and what it holds now
        rows[r].val = __builtin_bswap32(*reinterpret_cast<volatile uint32_t*>(g_base + g_heldVa));
    }
    if (r == 1 && c != 1 && g_tail.load(std::memory_order_acquire) >= g_heldPos)
    {
        ++rows[r].landed;
        rows[r].landedNs += ns;
    }
    const uint64_t now = NowNs();
    if (now - t0 < 5000000000ull)
        return;
    const uint64_t swaps = g_stats.swaps;
    const double f = double(swaps - swaps0 ? swaps - swaps0 : 1);
    const char* names[3] = { "drained", "held:ours", "held:other" };
    for (int i = 0; i < 3; ++i)
        fprintf(stderr, "[napcensus] %-10s per frame: clock %.2f ms x%.2f | irq %.2f ms x%.2f | "
                        "kick %.2f ms x%.2f | landed %.2f ms x%.2f | dry %.2f ms x%.2f | last %08X=%08X\n", names[i],
                double(rows[i].ns[0]) * 1e-6 / f, double(rows[i].n[0]) / f,
                double(rows[i].ns[1]) * 1e-6 / f, double(rows[i].n[1]) / f,
                double(rows[i].ns[2]) * 1e-6 / f, double(rows[i].n[2]) / f,
                double(rows[i].landedNs) * 1e-6 / f, double(rows[i].landed) / f,
                double(rows[i].dryNs) * 1e-6 / f, double(rows[i].dry) / f, rows[i].va, rows[i].val);
    memset(rows, 0, sizeof rows);
    t0 = now;
    swaps0 = swaps;
}

// W: the record is complete; let D have it. Called after every record that D must act
// on promptly (a store, a draw, a swap, an interrupt); register runs are published by
// the next such record, since nothing observes a run before the draw that follows it.
inline void Publish()
{
    g_lastRunHdr = ~0ull;   // whatever follows is a new record
    g_pub.store(g_head, std::memory_order_seq_cst);
    WakeD();
}

// CZ_DRAW_DELTA_CENSUS=1 — how much of a draw's state differs from the PREVIOUS draw's.
// The renderer re-derives every draw's pipeline, streams, textures and constant windows
// from the register file; a renderer that tracks changes (UnleashedRecomp's does) redoes a
// group only when it changed. This counts, per group, the draws where nothing did — by
// VALUE, so a register rewritten with what it already held counts as unchanged. It bounds
// what change tracking could skip. It compares ~3K dwords a draw: never time a run with it.
void DrawDeltaCensus(const DrawRec& r)
{
    struct Group { const char* name; uint32_t first, count; };
    static constexpr Group kGroups[] = {
        {"render state", 0x2000, 0x400},      {"texture fetches", 0x4800, 96},
        {"vertex fetches", 0x4860, 96},       {"vs constants", 0x4000, 0x400},
        {"ps constants", 0x4400, 0x400},      {"bool/loop", 0x4900, 0x28},
    };
    constexpr int kN = int(sizeof(kGroups) / sizeof(kGroups[0]));
    static std::vector<uint32_t> last(0x5000, 0);
    static uint64_t draws = 0, same[kN] = {}, sameShaders = 0, sameBind = 0, sameTexIfShaders = 0;
    static uint64_t vsHash = 0, psHash = 0;
    bool eq[kN];
    for (int i = 0; i < kN; ++i)
    {
        const Group& g = kGroups[i];
        eq[i] = memcmp(&last[g.first], g_regsD + g.first, size_t(g.count) * 4) == 0;
        if (!eq[i])
            memcpy(&last[g.first], g_regsD + g.first, size_t(g.count) * 4);
        same[i] += eq[i];
    }
    const bool sh = r.vs.hash == vsHash && r.ps.hash == psHash;
    vsHash = r.vs.hash;
    psHash = r.ps.hash;
    ++draws;
    sameShaders += sh;
    sameBind += sh && eq[0];
    sameTexIfShaders += sh && eq[1];
    if (draws % 500000 == 0)
    {
        const double n = double(draws) / 100.0;
        fprintf(stderr, "[drawdelta] of %llu draws, unchanged from the draw before: shaders %.1f%%",
                (unsigned long long)draws, double(sameShaders) / n);
        for (int i = 0; i < kN; ++i)
            fprintf(stderr, " | %s %.1f%%", kGroups[i].name, double(same[i]) / n);
        fprintf(stderr, " | shaders+render state %.1f%% | shaders+textures %.1f%%\n",
                double(sameBind) / n, double(sameTexIfShaders) / n);
        draws = sameShaders = sameBind = sameTexIfShaders = 0;
        for (uint64_t& v : same)
            v = 0;
    }
}

void RunDraw(const DrawRec& r)
{
    static const bool deltaCensus = [] {
        const char* e = getenv("CZ_DRAW_DELTA_CENSUS");
        return e && *e == '1';
    }();
    if (deltaCensus)
        DrawDeltaCensus(r);
    g_palCover = std::max(g_palCover, r.ctx.palCoverExtent);
    g_palPartial = std::max(g_palPartial, r.ctx.palPartialExtent);
    g_palCoverBursts += r.ctx.palCoverBursts;
    g_palPartialBursts += r.ctx.palPartialBursts;
    g_palHigh = r.ctx.palHighWater;
    g_cur = &r.ctx;
    VkRenderer_DrawQueued(g_base, r.d, g_regsD, r.vs, r.ps);
    g_cur = nullptr;
    ++g_stats.draws;
}

void RunInterrupt()
{
    // Ask W and wait (design point 2). W services the request at the top of its tick,
    // between packets, in its nap and inside its own space waits.
    const uint64_t ticket = g_irqRequested.fetch_add(1, std::memory_order_seq_cst) + 1;
    if (g_wNapping.load(std::memory_order_seq_cst))
    {
        std::lock_guard<std::mutex> lk(g_napMx);
        g_napCv.notify_one();
    }
    const uint64_t t0 = NowNs();
    uint32_t spins = 0;
    while (g_irqDelivered.load(std::memory_order_acquire) < ticket)
    {
        if (++spins < 20000)
            SPLIT_PAUSE();
        else
            std::this_thread::yield();
    }
    g_stats.dIrqWaitNs += NowNs() - t0;
    ++g_stats.interrupts;
}

// How far D may run past its last `g_tail` publish on DRAW records alone (macOS plan item
// 3, 2026-12-18). The release store after every record bounced `g_tail`'s line between the
// two cores on every draw (2.6% of `cz-draw`). Only two readers care, and neither needs a
// draw published: W's space check (the ring is 8M dwords by default and 512K at the
// CZ_PUMP_SPLIT_MB=2 minimum, so 4,096 of lag is at most 1/128 of it and `wSpaceWaits`
// stays 0) and the run-ahead table, which asks "has D LANDED this
// store?" — so every STORE is still published the moment it lands, as are interrupts,
// swaps, shader binds and the end of every Consume (the stream running dry).
// CZ_SPLIT_PUBLISH_EVERY=1 is the control arm: publish after every record, as before.
constexpr uint64_t kPublishDwords = 4096;

// D: consume records up to `limit`.
void Consume(uint64_t limit)
{
    static const bool publishEvery = [] {
        const char* e = getenv("CZ_SPLIT_PUBLISH_EVERY");
        return e && *e && strcmp(e, "0") != 0;
    }();
    uint64_t t = g_tailLocal;
    uint64_t published = t;   // the last value this call stored to g_tail
    while (t < limit)
    {
        // The stream is a sequence of lines DIRTY IN W's L2, and every header depends
        // on the one before it (the next position is this header's length) — a
        // dependent chain of cross-core misses the hardware prefetcher did not hide
        // (the first build's replay loop was 9.4% of D's cycles by itself).
        // Prefetching two and four lines ahead breaks the chain.
        __builtin_prefetch(g_log + ((t + 32) & kLogMask));
        __builtin_prefetch(g_log + ((t + 64) & kLogMask));
        const uint32_t h = g_log[t & kLogMask];
        const uint32_t kind = h >> 16;
        if (kind < kRegCount)
        {
            const uint32_t count = h & 0xFFFFu;
            memcpy(g_regsD + kind, g_log + ((t + 1) & kLogMask), size_t(count) * 4);
            t += count + 1;
            continue;
        }
        switch (h)
        {
            case kSkip:
                t = (t | kLogMask) + 1;   // the next lap
                continue;
            case kStore:
            {
                const uint32_t va = g_log[(t + 1) & kLogMask];
                const uint32_t value = g_log[(t + 2) & kLogMask];
                GuestStore32(g_base, va, value);
                FenceWait_Stored(g_base, va);
                ++g_stats.stores;
                g_lastKind = 2;
                t += 3;
                break;
            }
            case kIrq:
                t += 1;
                g_tailLocal = t;
                g_tail.store(t, std::memory_order_release);
                published = t;
                ++g_stats.tailPublishes;
                RunInterrupt();
                g_lastKind = 3;
                break;
            case kSwap:
            {
                const uint32_t front = g_log[(t + 1) & kLogMask];
                const uint32_t w = g_log[(t + 2) & kLogMask];
                const uint32_t hh = g_log[(t + 3) & kLogMask];
                t += 4;
                VkRenderer_OnSwap(g_base, front, w, hh);
                ThreadCounters::Frame();
                ThreadCounters::Tick("cz-draw");
                Host_Present(front, w, hh);
                SpeedrunBlock_Publish(g_base);   // the other swap site; see pm4.cpp
                cz_timebase::AdvanceFrame();
                ++g_stats.swaps;
                g_lastKind = 4;
                break;
            }
            case kTileClear:
                VkRenderer_ClearRightTile(g_log[(t + 1) & kLogMask], g_log[(t + 2) & kLogMask],
                                          g_log[(t + 3) & kLogMask]);
                t += 4;
                break;
            case kShader:
            {
                const uint32_t type = g_log[(t + 1) & kLogMask];
                const uint32_t size = g_log[(t + 2) & kLogMask];
                const uint64_t hash = uint64_t(g_log[(t + 3) & kLogMask]) |
                                      (uint64_t(g_log[(t + 4) & kLogMask]) << 32);
                const uint64_t ptr = uint64_t(g_log[(t + 5) & kLogMask]) |
                                     (uint64_t(g_log[(t + 6) & kLogMask]) << 32);
                t += 7;
                uint8_t* code = reinterpret_cast<uint8_t*>(uintptr_t(ptr));
                VkRenderer_OnShaderBind(type, hash, code, size);
                free(code);
                break;
            }
            default:
                if (kind == kDrawKind)
                {
                    const uint32_t n = h & 0xFFFFu;   // == kDrawDwords
                    DrawRec r;
                    memcpy(&r, g_log + ((t + 1) & kLogMask), size_t(n) * 4);
                    t += n + 1;
                    RunDraw(r);
                    g_lastKind = 1;
                    // A draw obliges W to nothing: publish only every kPublishDwords.
                    if (!publishEvery && t - published < kPublishDwords)
                    {
                        g_tailLocal = t;
                        continue;
                    }
                    break;
                }
                // An unknown header is a corrupt stream; stop rather than guess.
                fprintf(stderr, "[split] CORRUPT STREAM at %llu: header %08X — D stops\n",
                        (unsigned long long)t, h);
                g_tailLocal = t;
                for (;;)
                    std::this_thread::sleep_for(std::chrono::seconds(1));
        }
        // Publish consumption after every non-run record except a draw within
        // kPublishDwords of the last publish: W's space check and the run-ahead table read
        // it, and a run is never the last record before a draw.
        g_tailLocal = t;
        g_tail.store(t, std::memory_order_release);
        published = t;
        ++g_stats.tailPublishes;
    }
    g_tailLocal = t;
    if (published != t)
    {
        g_tail.store(t, std::memory_order_release);
        ++g_stats.tailPublishes;
    }
}

void DrawThread()
{
    ThreadBudget_NameSelf("cz-draw");
    for (;;)
    {
        uint64_t pub = g_pub.load(std::memory_order_acquire);
        if (pub != g_tailLocal)
        {
            Consume(pub);
            continue;
        }
        // Nothing to do. ~200 us of spinning before the futex: at load the stream runs
        // dry a few times a frame for tens of microseconds each (W is gated by the guest
        // producing packets), and a park/unpark round trip costs more than the gap.
        const uint64_t tIdle = NowNs();
        g_dIdleSince.store(tIdle, std::memory_order_release);
        for (int i = 0; i < 16000 && pub == g_tailLocal; ++i)
        {
            SPLIT_PAUSE();
            pub = g_pub.load(std::memory_order_acquire);
        }
        if (pub == g_tailLocal)
        {
            ++g_stats.dEmptyWaits;
            g_dSleeping.store(true, std::memory_order_seq_cst);
            std::unique_lock<std::mutex> lk(g_parkMx);
            g_parkCv.wait(lk, [&] {
                return g_pub.load(std::memory_order_seq_cst) != g_tailLocal;
            });
            g_dSleeping.store(false, std::memory_order_seq_cst);
        }
        g_dIdleSince.store(0, std::memory_order_release);
        const uint64_t idle = NowNs() - tIdle;
        g_stats.dIdleNs += idle;
        g_stats.dIdleByKindNs[g_lastKind < 5 ? g_lastKind : 0] += idle;
    }
}

} // namespace

bool Start(uint8_t* base, void (*deliverInterrupt)())
{
    // THE DEFAULT (part 117 §4.4): ON from six physical cores, AND on a 4c/8t part —
    // the part-107 stand-in shape, measured on this box under `taskset -c 0-3,8-11`:
    // 12.37 -> 11.06 ms at 8,500 draws with the split forced on, one run each. OFF on a
    // 4c/4t part (unmeasured: W + D + the guest's two + two guards on four threads) and
    // below. CZ_PUMP_SPLIT=1 forces it on anywhere, =0 forces the one-thread pump
    // anywhere; either spelling is the same-binary control arm.
    const char* e = getenv("CZ_PUMP_SPLIT");
    const unsigned physical = ThreadBudget_PhysicalCores();
    const unsigned logical = ThreadBudget_LogicalCpus();
    const bool on = (e && *e) ? (*e != '0') : (physical >= 6 || logical >= 8);
    if (!on)
    {
        if (!(e && *e))
            fprintf(stderr, "[split] one-thread pump: %u physical cores / %u logical "
                            "(the default needs 6 physical or 8 logical); CZ_PUMP_SPLIT=1 "
                            "forces the two-core pump\n", physical, logical);
        return false;
    }
    if (getenv("CZ_D3D_DRAW"))
    {
        fprintf(stderr, "[split] CZ_PUMP_SPLIT refused under CZ_D3D_DRAW: the split is the "
                        "PM4 feed's; the API feed has its own thread\n");
        return false;
    }
    g_base = base;
    g_deliver = deliverInterrupt;
    if (const char* mb = getenv("CZ_PUMP_SPLIT_MB"))
    {
        const unsigned m = unsigned(atoi(mb));
        if (m >= 2 && m <= 64 && (m & (m - 1)) == 0)
        {
            kLogDwords = m * (1u << 18);
            kLogMask = kLogDwords - 1;
        }
        else
            fprintf(stderr, "[split] CZ_PUMP_SPLIT_MB=%s ignored (a power of two, 2..64)\n", mb);
    }
    g_log = static_cast<uint32_t*>(calloc(kLogDwords, sizeof(uint32_t)));
    if (!g_log)
    {
        fprintf(stderr, "[split] stream allocation failed — one-thread pump\n");
        return false;
    }
    // D's replica starts as W's file is now (all zero before the first walk).
    memcpy(g_regsD, Pm4_Registers(), sizeof g_regsD);
#if defined(__linux__)
    g_haveWClock = pthread_getcpuclockid(pthread_self(), &g_wClock) == 0;
#elif defined(_WIN32)
    // Never closed: the walk thread lives as long as the process.
    g_wThread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, GetCurrentThreadId());
    g_haveWClock = g_wThread != nullptr;
#elif defined(__APPLE__)
    g_wMachThread = pthread_mach_thread_np(pthread_self());
    g_haveWClock = g_wMachThread != MACH_PORT_NULL;
#endif
    ThreadBudget_Note("draw", 1,
                      "CZ_PUMP_SPLIT=1: the renderer on its own core; the pump thread keeps "
                      "the walk, the register file, the waits and the ISRs");
    std::thread(DrawThread).detach();
    g_on = true;
    fprintf(stderr, "[split] two-core pump %s (%u physical cores) — the PM4 walk stays on "
                    "cz-pump; draws, stores, swaps and interrupts execute in stream order "
                    "on cz-draw (one %u MB stream). CZ_PUMP_SPLIT=0 is the one-thread "
                    "control\n",
            (e && *e) ? "by CZ_PUMP_SPLIT=1" : "by default", physical,
            unsigned(kLogDwords * 4 / (1024 * 1024)));
    return true;
}

void LogRun(uint32_t index, uint32_t count, const uint32_t* src)
{
    // Extend the trailing run when this one continues it and fits before the lap's end.
    if (g_lastRunHdr != ~0ull && index == g_lastRunEnd)
    {
        const uint32_t have = g_log[g_lastRunHdr & kLogMask] & 0xFFFFu;
        const uint32_t off = uint32_t(g_head & kLogMask);
        if (have + count <= 0xFFFFu && off + count <= kLogDwords)
        {
            for (;;)
            {
                if (g_head + count - g_tailSeen <= kLogDwords)
                    break;
                g_tailSeen = g_tail.load(std::memory_order_acquire);
                if (g_head + count - g_tailSeen <= kLogDwords)
                    break;
                ++g_stats.wSpaceWaits;
                ServiceInterrupts();
                std::this_thread::yield();
            }
            memcpy(g_log + off, src, size_t(count) * 4);
            g_log[g_lastRunHdr & kLogMask] = (g_lastRunEnd - have) << 16 | (have + count);
            g_head += count;
            g_lastRunEnd += count;
            g_stats.logDwords += count;
            ++g_stats.runsMerged;
            return;
        }
    }
    while (count)
    {
        const uint32_t n = count > 0xFFFFu ? 0xFFFFu : count;
        uint32_t* p = Reserve(uint64_t(n) + 1);
        p[0] = (index << 16) | n;
        memcpy(p + 1, src, size_t(n) * 4);
        g_lastRunHdr = g_head;
        g_lastRunEnd = index + n;
        g_head += uint64_t(n) + 1;
        g_stats.logDwords += n;
        ++g_stats.runs;
        index += n;
        src += n;
        count -= n;
    }
}

void EnqueueDraw(const Pm4Draw& d, const Pm4ShaderBinding& vs, const Pm4ShaderBinding& ps,
                 const DrawCtx& ctx)
{
    uint32_t* p = Reserve(kDrawDwords + 1);
    p[0] = (kDrawKind << 16) | kDrawDwords;
    DrawRec r;
    r.d = d;
    r.vs = vs;
    r.ps = ps;
    r.ctx = ctx;
    memcpy(p + 1, &r, sizeof r);
    g_head += kDrawDwords + 1;
    ++g_stats.ops;
    Publish();
}

void EnqueueStore(uint32_t va, uint32_t value)
{
    uint32_t* p = Reserve(3);
    p[0] = kStore;
    p[1] = va;
    p[2] = value;
    g_head += 3;
    {
        uint32_t i = 0;
        for (; i < g_storeTrackN; ++i)
            if (g_storeTrack[i].va == va)
                break;
        if (i == g_storeTrackN && i < kStoreTrack)
            g_storeTrack[g_storeTrackN++].va = va;
        if (i < kStoreTrack)
        {
            g_storeTrack[i].pos = g_head;
            g_storeTrack[i].value = value;
        }
    }
    ++g_stats.storesQueued;
    Publish();
}

void EnqueueInterrupt()
{
    uint32_t* p = Reserve(1);
    p[0] = kIrq;
    g_head += 1;
    ++g_stats.ops;
    Publish();
}

void EnqueueTileClear(uint32_t control, uint32_t color, uint32_t depth)
{
    uint32_t* p = Reserve(4);
    p[0] = kTileClear;
    p[1] = control;
    p[2] = color;
    p[3] = depth;
    g_head += 4;
    ++g_stats.ops;
    Publish();
}

void EnqueueSwap(uint32_t frontBuffer, uint32_t width, uint32_t height)
{
    ThreadCounters::Tick("cz-pump");
    uint32_t* p = Reserve(4);
    p[0] = kSwap;
    p[1] = frontBuffer;
    p[2] = width;
    p[3] = height;
    g_head += 4;
    ++g_stats.ops;
    Publish();
}

void EnqueueShaderBind(uint32_t type, uint64_t hash, const uint8_t* code, uint32_t sizeDwords)
{
    uint8_t* copy = static_cast<uint8_t*>(malloc(size_t(sizeDwords) * 4));
    if (!copy)
        return;
    memcpy(copy, code, size_t(sizeDwords) * 4);
    const uint64_t ptr = uint64_t(uintptr_t(copy));
    uint32_t* p = Reserve(7);
    p[0] = kShader;
    p[1] = type;
    p[2] = sizeDwords;
    p[3] = uint32_t(hash);
    p[4] = uint32_t(hash >> 32);
    p[5] = uint32_t(ptr);
    p[6] = uint32_t(ptr >> 32);
    g_head += 7;
    ++g_stats.ops;
    Publish();
}

void Nap(int us, int64_t vblankInNs)
{
    if (!g_on)
    {
        std::this_thread::sleep_for(std::chrono::microseconds(us));
        return;
    }
    // CZ_PUMP_NAP=1 — the latency bound for CZ_PUMP_WAKE, not a setting: nap exactly as
    // long as asked, by a paused spin that burns the core. wait_for on Windows rounds
    // 5-100 us up to whole scheduler ticks (1.0-2.0 ms, median ~1.4, timeBeginPeriod(1)).
    static const bool spinNap = [] {
        const char* e = getenv("CZ_PUMP_NAP");
        const bool on = e && *e == '1';
        if (on)
            fprintf(stderr, "[split] CZ_PUMP_NAP=1 — the walk naps by spinning\n");
        return on;
    }();
    if (spinNap)
    {
        const uint64_t end = NowNs() + uint64_t(us) * 1000u;
        while (NowNs() < end && g_irqRequested.load(std::memory_order_acquire) ==
                                    g_irqDelivered.load(std::memory_order_relaxed))
            for (int i = 0; i < 16; ++i)
                SPLIT_PAUSE();
        return;
    }
    g_wNapping.store(true, std::memory_order_seq_cst);
    const auto irqDue = [] {
        return g_irqRequested.load(std::memory_order_seq_cst) !=
               g_irqDelivered.load(std::memory_order_relaxed);
    };
    const auto kicked = [] { return g_kicks.load(std::memory_order_seq_cst) != g_kicksSeen; };
    const uint64_t napStart = NowNs();
#if defined(_WIN32)
    // Held for the vblank with D dry: wait for the deadline itself, by spinning, but only
    // its last 2 ms. With no cap (a 1 ms period) that is the whole wait, about once a frame.
    // Under a cap the period is long (6.67 ms at 75 fps), and ordinary naps, 1-2 ms each,
    // carry the walk to within reach first. The first version spun up to 5 ms: on a laptop at
    // its power limit that slowed every other thread, 52.7 -> 47.6 fps at the crowd under a
    // 75 fps cap (one run a side). Four spins in a row without the walk getting past the wait
    // mean the release is not the vblank's, and the ordinary nap takes over until it moves.
    constexpr int64_t kSpinNs = 2000000;
    static uint32_t heldRow = 0;
    const bool heldForGuest = g_heldVa && !g_heldPos;
    const bool inReach = vblankInNs <= kSpinNs;
    heldRow = !heldForGuest ? 0 : inReach ? heldRow + 1 : heldRow;
    if (WakeArm() == 1 && heldForGuest && inReach && heldRow <= 4 &&
        g_dIdleSince.load(std::memory_order_acquire))
    {
        const uint64_t due = napStart + uint64_t(std::max<int64_t>(vblankInNs, 0));
        while (NowNs() < due && !irqDue())
            for (int i = 0; i < 16; ++i)
                SPLIT_PAUSE();
    }
    else
#endif
    if (!irqDue() && !kicked())
    {
        std::unique_lock<std::mutex> lk(g_napMx);
        g_napCv.wait_for(lk, std::chrono::microseconds(us), [&] { return irqDue() || kicked(); });
    }
    g_wNapping.store(false, std::memory_order_seq_cst);
    NapCensus(NowNs() - napStart, irqDue(), kicked());
    g_heldVa = 0;
    g_heldPos = 0;
    if (WakeArm())
    {
        // Read BEFORE the caller reads the write pointer: a kick after this line leaves the
        // counts unequal and the next nap returns at once, so none can be slept through.
        const uint64_t k = g_kicks.load(std::memory_order_seq_cst);
        static uint64_t naps = 0, byKick = 0, byIrq = 0;
        ++naps;
        byKick += k != g_kicksSeen;
        byIrq += irqDue();
        g_kicksSeen = k;
        if ((naps & 0xFFFF) == 0)
            fprintf(stderr, "[split] kick-wake: %llu naps, %llu ended by a kick, %llu by an "
                            "interrupt, the rest by the clock; %llu kicks, %llu found the walk "
                            "napping\n",
                    (unsigned long long)naps, (unsigned long long)byKick,
                    (unsigned long long)byIrq, (unsigned long long)k,
                    (unsigned long long)g_kickWakes.load(std::memory_order_relaxed));
    }
}

void NoteKick()
{
    if (!g_on || !WakeArm())
        return;
    // seq_cst on both sides (Nap stores g_wNapping, then reads g_kicks): either W sees this
    // kick before it sleeps or we see W napping. The lock closes the gap between W's check
    // and its sleep.
    g_kicks.fetch_add(1, std::memory_order_seq_cst);
    if (!g_wNapping.load(std::memory_order_seq_cst))
        return;
    g_kickWakes.fetch_add(1, std::memory_order_relaxed);
    { std::lock_guard<std::mutex> lk(g_napMx); }
    g_napCv.notify_one();
}

void ServiceInterrupts()
{
    while (g_irqDelivered.load(std::memory_order_relaxed) <
           g_irqRequested.load(std::memory_order_acquire))
    {
        if (g_deliver)
            g_deliver();
        ++g_stats.irqDelivered;
        g_irqDelivered.fetch_add(1, std::memory_order_release);
    }
}

const DrawCtx* CurrentDraw() { return g_cur; }

Pm4VsPaletteWrites TakePalette()
{
    const Pm4VsPaletteWrites w{ g_palCover, g_palPartial, g_palCoverBursts, g_palPartialBursts };
    g_palCover = g_palPartial = 0;
    g_palCoverBursts = g_palPartialBursts = 0;
    return w;
}

uint32_t PendingPaletteExtent() { return std::max(g_palCover, g_palPartial); }

uint32_t PaletteHighWater() { return g_palHigh; }

double WalkCpuSeconds()
{
#if defined(__linux__)
    if (!g_on || !g_haveWClock)
        return -1.0;
    timespec ts{};
    if (clock_gettime(g_wClock, &ts) != 0)
        return -1.0;
    return double(ts.tv_sec) + double(ts.tv_nsec) * 1e-9;
#elif defined(_WIN32)
    // Kernel + user time in 100 ns units. Windows charges it at the scheduler's clock
    // tick, which main.cpp's timeBeginPeriod(1) makes 1 ms: coarse per frame, fine over
    // the [fps] line's 5 s window.
    if (!g_on || !g_haveWClock)
        return -1.0;
    FILETIME c, e, k, u;
    if (!GetThreadTimes(g_wThread, &c, &e, &k, &u))
        return -1.0;
    const uint64_t kt = (uint64_t(k.dwHighDateTime) << 32) | k.dwLowDateTime;
    const uint64_t ut = (uint64_t(u.dwHighDateTime) << 32) | u.dwLowDateTime;
    return double(kt + ut) * 1e-7;
#elif defined(__APPLE__)
    if (!g_on || !g_haveWClock)
        return -1.0;
    thread_basic_info_data_t info{};
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    if (thread_info(g_wMachThread, THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info),
                    &count) != KERN_SUCCESS)
        return -1.0;
    return double(info.user_time.seconds + info.system_time.seconds)
         + 1e-6 * double(info.user_time.microseconds + info.system_time.microseconds);
#else
    return -1.0;
#endif
}

Stats GetStats() { return g_stats; }

bool PendingStoreValue(uint32_t va, uint32_t* value)
{
    if (!g_on)
        return false;
    for (uint32_t i = 0; i < g_storeTrackN; ++i)
        if (g_storeTrack[i].va == va)
        {
            if (g_storeTrack[i].pos <= g_tail.load(std::memory_order_acquire))
                return false;   // D has landed it; memory is the truth
            *value = g_storeTrack[i].value;
            return true;
        }
    return false;
}

void ClearHeld()
{
    g_heldVa = 0;
    g_heldPos = 0;
}

void NoteWaitSatisfiedByPending() { ++g_stats.waitsByPending; }

void NoteWaitUnmet(uint32_t va)
{
    if (!g_on)
        return;
    ++g_stats.waitsUnmet;
    g_heldVa = va;
    g_heldPos = 0;
    for (uint32_t i = 0; i < 4; ++i)
    {
        if (g_stats.waitVa[i] == va || g_stats.waitVa[i] == 0)
        {
            g_stats.waitVa[i] = va;
            ++g_stats.waitVaCount[i];
            break;
        }
    }
    for (uint32_t i = 0; i < g_storeTrackN; ++i)
        if (g_storeTrack[i].va == va)
        {
            if (g_storeTrack[i].pos > g_tail.load(std::memory_order_acquire))
            {
                ++g_stats.waitsOnOurStore;
                g_heldPos = g_storeTrack[i].pos;
            }
            return;
        }
}

} // namespace split
