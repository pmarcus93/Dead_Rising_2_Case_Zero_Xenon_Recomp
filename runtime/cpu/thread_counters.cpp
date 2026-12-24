#include "thread_counters.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "guest_thread.h"

#if defined(__APPLE__)
#include <dlfcn.h>
#include <mach/mach_time.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace ThreadCounters
{
namespace
{
uint64_t WindowFrames()
{
    const char* e = getenv("CZ_THREAD_COUNTERS");
    const long n = e ? atol(e) : 0;
#if !defined(__APPLE__)
    if (n > 0)
        fprintf(stderr, "[counters] CZ_THREAD_COUNTERS is not built for this platform\n");
    return 0;
#else
    return n > 0 ? uint64_t(n) : 0;
#endif
}
const uint64_t g_window = WindowFrames();
}   // namespace

const bool g_on = g_window != 0;
std::atomic<uint64_t> g_frames{ 0 };

#if defined(__APPLE__)
namespace
{
// thread_selfcounts(THSC_TIME_CPI_PER_PERF_LEVEL): one entry per core type, fastest first.
// The call is in libsystem_kernel but in no public header, so it is looked up at run time.
// Checked on an M4 Pro against a loop of known length: 1.2 G instructions, 4.5 GHz.
struct Counts
{
    uint64_t instructions, cycles, userTime, systemTime;   // times in mach ticks
};
constexpr uint32_t kTimeCpiPerPerfLevel = 4;
constexpr int kMaxLevels = 4;
using SelfCounts = int (*)(uint32_t kind, void* out, size_t bytes);

bool Read(Counts (&c)[kMaxLevels])
{
    static const SelfCounts fn = SelfCounts(dlsym(RTLD_DEFAULT, "thread_selfcounts"));
    for (Counts& level : c)
        level = {};
    if (fn && fn(kTimeCpiPerPerfLevel, c, sizeof c) == 0)
        return true;
    static std::atomic<bool> said{ false };
    if (!said.exchange(true))
        fprintf(stderr, "[counters] this system refuses thread_selfcounts: no lines will follow\n");
    return false;
}

double TicksToMs(uint64_t t)
{
    static const double k = [] {
        mach_timebase_info_data_t tb{};
        mach_timebase_info(&tb);
        return 1e-6 * double(tb.numer) / double(tb.denom);
    }();
    return double(t) * k;
}

// The energy the kernel bills this process for: the CPU's, not the GPU's. Watts say how close
// a run is to the heat limit, millijoules a frame say what a frame costs whatever the clock.
void ReportEnergy(uint64_t frame, uint64_t frames)
{
    using Usage = int (*)(int pid, int flavor, void* out);
    static const Usage fn = Usage(dlsym(RTLD_DEFAULT, "proc_pid_rusage"));
    static uint64_t lastNj = 0, lastFastNj = 0, lastNs = 0;   // cz-draw only
    rusage_info_v6 u{};
    if (!fn || fn(getpid(), RUSAGE_INFO_V6, &u) != 0 || u.ri_energy_nj == 0)
    {
        static bool said = false;
        if (!said)
            fprintf(stderr, "[counters] this system gives no CPU energy figure\n");
        said = true;
        return;
    }
    const uint64_t ns = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    if (lastNs)
    {
        const double nj = double(u.ri_energy_nj - lastNj);
        fprintf(stderr,
                "[counters] frame %llu  process CPU energy  %.2f W  %.1f mJ a frame  fast cores "
                "%.0f%%  %.1f fps\n",
                (unsigned long long)frame, nj / double(ns - lastNs), nj * 1e-6 / double(frames),
                nj > 0 ? 100.0 * double(u.ri_penergy_nj - lastFastNj) / nj : 0.0,
                double(frames) * 1e9 / double(ns - lastNs));
    }
    lastNj = u.ri_energy_nj;
    lastFastNj = u.ri_penergy_nj;
    lastNs = ns;
}
}   // namespace

void Report(const char* name)
{
    struct Mine
    {
        uint64_t frame = 0;
        Counts c[kMaxLevels];
        bool have = false, dead = false;
    };
    static thread_local Mine last;
    const uint64_t frame = g_frames.load(std::memory_order_relaxed);
    if (last.dead || (last.have && frame - last.frame < g_window))
        return;
    Counts now[kMaxLevels];
    if (!Read(now))
    {
        last.dead = true;
        return;
    }
    const double n = double(frame - last.frame);
    if (last.have)
    {
        Counts sum{};
        double ms[kMaxLevels] = {}, ghz[kMaxLevels] = {};
        for (int i = 0; i < kMaxLevels; i++)
        {
            const uint64_t cyc = now[i].cycles - last.c[i].cycles;
            const uint64_t sys = now[i].systemTime - last.c[i].systemTime;
            const uint64_t t = now[i].userTime - last.c[i].userTime + sys;
            sum.instructions += now[i].instructions - last.c[i].instructions;
            sum.cycles += cyc;
            sum.systemTime += sys;
            ms[i] = TicksToMs(t);
            ghz[i] = ms[i] > 0 ? double(cyc) / ms[i] * 1e-6 : 0.0;
        }
        const double total = ms[0] + ms[1] + ms[2] + ms[3];
        if (total / n >= 0.05)   // the title has dozens of threads that hardly run
        {
            const std::string guest = name ? std::string() : GuestThread::NameOfThisThread();
            fprintf(stderr,
                    "[counters] frame %llu  %-14s %6.2f ms  %6.2f M instr  CPI %.2f  "
                    "fast %.2f GHz  slow %.2f GHz  slow share %3.0f%%  kernel %3.0f%%\n",
                    (unsigned long long)frame, name ? name : guest.c_str(), total / n,
                    double(sum.instructions) / n * 1e-6,
                    sum.instructions ? double(sum.cycles) / double(sum.instructions) : 0.0, ghz[0],
                    ghz[1], 100.0 * ms[1] / total, 100.0 * TicksToMs(sum.systemTime) / total);
        }
    }
    if (name && strcmp(name, "cz-draw") == 0)
        ReportEnergy(frame, frame - last.frame);
    last.frame = frame;
    for (int i = 0; i < kMaxLevels; i++)
        last.c[i] = now[i];
    last.have = true;
}
#else
void Report(const char*) {}
#endif
}   // namespace ThreadCounters
