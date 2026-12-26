#include "present_pacing.h"

#include <algorithm>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <time.h>
#endif

namespace PresentPacing
{
Policy Classify(uint64_t frameNs, uint64_t refreshNs, bool allowFractional)
{
    Policy p;
    p.frameNs = frameNs;
    p.refreshNs = refreshNs;
    if (!frameNs || !refreshNs)
    {
        p.reason = "no refresh period or no cap";
        return p;
    }
    // ratio < 1.02, in integers: 100 * P < 102 * R.
    if (frameNs * 100 < refreshNs * 102)
    {
        p.reason = "cap at or above the refresh rate: FIFO already paces it";
        return p;
    }
    const uint64_t k = (frameNs + refreshNs / 2) / refreshNs;
    const uint64_t whole = k * refreshNs;
    const uint64_t diff = whole > frameNs ? whole - frameNs : frameNs - whole;
    if (k >= 2 && diff * 100 <= frameNs * 3)
    {
        p.mode = Mode::Whole;
        p.k = uint32_t(k);
        p.periodNs = whole;
        p.reason = "whole refreshes per frame";
        return p;
    }
    if (!allowFractional)
    {
        p.reason = "not a whole number of refreshes and fractional cadence is off "
                   "(CZ_VK_PACE_FRACTIONAL=0)";
        return p;
    }
    p.mode = Mode::Fractional;
    p.periodNs = frameNs;
    p.reason = "fractional cadence";
    return p;
}

// The first refresh on the grid through `anchor` at or after `t`, accepting one up to
// R/8 BEFORE `t`: measured display times jitter by microseconds, and without the slack
// an ideal time a hair past a refresh would be pushed a whole refresh later.
static uint64_t GridAtOrAfter(uint64_t t, uint64_t anchor, uint64_t r)
{
    if (t <= anchor)
        return anchor;
    const uint64_t slack = r / 8;
    const uint64_t d = t - anchor;
    const uint64_t n = d > slack ? (d - slack + r - 1) / r : 0;
    return anchor + n * r;
}

void LeadControl::NoteGpu(uint64_t ns)
{
    gpuPeakNs = std::max(ns, gpuPeakNs - gpuPeakNs / 64);
}

void LeadControl::NoteShown(bool late, const Policy& p)
{
    ++sinceLate;
    const bool first = late && !lastLate;
    lastLate = late;
    if (late)
    {
        ++lates;
        // LATE FRAME AFTER LATE FRAME IS NOT A SHORT LEAD. It is the backlog of one hitch,
        // or a compositor that ignores the target (a macOS window: every frame 8 refreshes
        // late whatever was asked). A longer lead cures neither and is pure delay.
        if (++lateRun >= 8)
            extraNs = 0;
        // Nor is ONE late frame: hitches happen. Two separate ones close together are.
        if (first)
        {
            if (sinceLate < 300)
                extraNs = std::min(extraNs + p.refreshNs / 4, p.frameNs / 2);
            sinceLate = 0;
        }
        onTime = 0;
        return;
    }
    lateRun = 0;
    if (++onTime >= 300)
    {
        onTime = 0;
        extraNs -= std::min(extraNs, p.refreshNs / 8);
    }
}

uint64_t LeadControl::LeadNs(const Policy& p) const
{
    // The allowance covers what the GPU timestamps do not: MoltenVK's encode on its own
    // queue, the MetalFX pass, the hand-off to the display. Measured on an M4 Pro as
    // present_wait's completion - present call - GPU time: 4.6 ms median, 6.3 at p90. At
    // 3 ms, targets landed about 1 ms before the frame was done and it slipped a refresh.
    constexpr uint64_t kAllowanceNs = 6'500'000;
    return std::min(gpuPeakNs + kAllowanceNs + extraNs, p.frameNs);
}

bool LeadControl::Pull(int64_t slackNs, const Policy& p)
{
    if (sincePull != UINT32_MAX && ++sincePull == 600)
    {
        window = 30;             // the last pull held: forget the back-off
        sincePull = UINT32_MAX;
    }
    minSlackNs = std::min(minSlackNs, slackNs);
    if (++seen < window)
        return false;
    // A quarter refresh stays in hand, so the pull is not undone by ordinary jitter.
    const bool pull = minSlackNs >= int64_t(p.refreshNs + p.refreshNs / 4);
    ResetWindow();
    return pull;
}

bool LateOnDisplay(uint64_t shownNs, uint64_t targetNs, const Policy& p)
{
    // Three quarters, not half: some panels show every frame a constant half refresh after
    // its target (NextLowLatency), and a slipped frame is a whole one late.
    return shownNs > targetNs + p.refreshNs * 3 / 4;
}

void LeadControl::NotePush()
{
    if (sincePull != UINT32_MAX)
        window = std::min(window * 2, 480u);
    sincePull = UINT32_MAX;
    ResetWindow();
}

// The low-latency absolute form. Same chain and same grid as the control below; only the
// limits differ (LeadControl), and WHOLE leans towards the measured grid, because a chain
// that is rarely rebased would otherwise walk off it.
static uint64_t NextLowLatency(Scheduler& s, const Policy& p, uint64_t anchorNs,
                               uint64_t nowNs, LeadControl& lead)
{
    const uint64_t r = p.refreshNs;
    const uint64_t ready = nowNs + lead.LeadNs(p);
    uint64_t ideal = s.lastTargetNs ? s.idealNs + p.periodNs : 0;
    bool rebased = false;
    if (!s.lastTargetNs || ideal < ready || ideal > nowNs + 2 * p.periodNs)
    {
        if (s.lastTargetNs)
            lead.NotePush();
        ideal = ready + r / 4;
        rebased = true;
        ++s.rebases;
    }
    else if (lead.Pull(int64_t(ideal - ready), p) && ideal - r >= s.lastTargetNs + r)
    {
        ideal -= r;
        lead.sincePull = 0;
        ++lead.pulls;
    }
    uint64_t target;
    if (p.mode == Mode::Whole)
    {
        // A new chain starts on the first refresh the frame can make. A running one keeps
        // its own even steps and is only LEANED towards the measured grid, 1/64 of a small
        // error a frame, enough for a clock drift of parts per thousand. Never snap it: a
        // ProMotion panel can show frames on half refreshes, wherever the targets put them,
        // so a snapped chain chases its own last frame (3.5, 4, 5 refreshes, 2026-12-25).
        // An error near half a refresh is that case and is left alone.
        if (rebased)
            ideal = GridAtOrAfter(ideal, anchorNs, r);
        else
        {
            const int64_t d = int64_t(ideal - anchorNs) % int64_t(r);
            const int64_t err = d > int64_t(r / 2) ? d - int64_t(r)
                              : d < -int64_t(r / 2) ? d + int64_t(r) : d;
            if (err < int64_t(r / 4) && err > -int64_t(r / 4))
                ideal -= err / 64;
        }
        target = ideal;
    }
    else
        target = GridAtOrAfter(ideal, anchorNs, r);
    if (s.lastTargetNs && target < s.lastTargetNs + r)
        target = s.lastTargetNs + r;
    s.lastTargetNs = target;
    s.idealNs = ideal;
    ++s.scheduled;
    // Ask for an eighth of a refresh BEFORE the refresh meant: a target exactly on one is
    // missed whenever that refresh comes microseconds early, and costs a whole one.
    return target - r / 8;
}

uint64_t Scheduler::Next(const Policy& p, uint64_t anchorNs, uint64_t nowNs,
                         LeadControl* lead)
{
    if (p.mode == Mode::Off || !anchorNs)
        return 0;
    if (lead)
        return NextLowLatency(*this, p, anchorNs, nowNs, *lead);
    const uint64_t P = p.periodNs;
    const uint64_t r = p.refreshNs;
    uint64_t ideal = 0, target = 0;
    if (lastTargetNs)
    {
        ideal = idealNs + P;
        // WHOLE: the chain itself (kR apart, on the grid by construction). FRACTIONAL:
        // the refresh at or after the exact ideal time, on the grid of the latest
        // measured present, so an error in the refresh period cannot walk the targets
        // off the display's real refresh phase.
        target = p.mode == Mode::Whole ? ideal : GridAtOrAfter(ideal, anchorNs, r);
    }
    if (!lastTargetNs || ideal < nowNs + P / 2 || ideal > nowNs + 2 * P)
    {
        const uint64_t want = nowNs + P * 3 / 4;
        target = GridAtOrAfter(want, anchorNs, r);
        if (target < want)          // the R/8 slack is for the ideal, not for a rebase
            target += r;
        // WHOLE restarts its chain on the refresh (the macOS rule). FRACTIONAL restarts
        // its ideal clock at `want` itself: the refresh it lands on is rounded per
        // frame anyway, and carrying the rounding forward would add up to a refresh of
        // latency to every frame until the next rebase.
        ideal = p.mode == Mode::Whole ? target : want;
        ++rebases;
    }
    if (lastTargetNs && target < lastTargetNs + r)
        target = lastTargetNs + r;  // in order, and never the refresh already taken
    lastTargetNs = target;
    idealNs = ideal;
    ++scheduled;
    return target;
}

uint32_t HoldCadence::Next(const Policy& p)
{
    if (p.mode == Mode::Off || !p.refreshNs)
        return 0;
    if (p.mode == Mode::Whole)
        return p.k;
    // accNs < R on entry and P > R, so h >= 1; h is floor(ratio) or floor(ratio) + 1.
    accNs += p.frameNs;
    const uint64_t h = accNs / p.refreshNs;
    accNs -= h * p.refreshNs;
    return uint32_t(h);
}

const char* ClockName(Clock c)
{
    switch (c)
    {
        case Clock::Qpc: return "QueryPerformanceCounter";
        case Clock::Monotonic: return "CLOCK_MONOTONIC";
        case Clock::MonotonicRaw: return "CLOCK_MONOTONIC_RAW";
        case Clock::UptimeRaw: return "CLOCK_UPTIME_RAW";
        default: return "unknown";
    }
}

#if defined(_WIN32)
static uint64_t QpcFrequency()
{
    static const uint64_t f = [] {
        LARGE_INTEGER q;
        QueryPerformanceFrequency(&q);
        return uint64_t(q.QuadPart);
    }();
    return f;
}
#endif

bool ClockAvailable(Clock c)
{
#if defined(_WIN32)
    return c == Clock::Qpc;
#elif defined(__APPLE__)
    return c == Clock::UptimeRaw || c == Clock::Monotonic || c == Clock::MonotonicRaw;
#else
    return c == Clock::Monotonic || c == Clock::MonotonicRaw;
#endif
}

uint64_t ClockNowNs(Clock c)
{
    if (!ClockAvailable(c))
        return 0;
#if defined(_WIN32)
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return ClockToNs(c, uint64_t(q.QuadPart));
#else
#if defined(__APPLE__)
    if (c == Clock::UptimeRaw)
        return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
#endif
    timespec ts{};
    clock_gettime(c == Clock::MonotonicRaw ? CLOCK_MONOTONIC_RAW : CLOCK_MONOTONIC, &ts);
    return uint64_t(ts.tv_sec) * 1'000'000'000ull + uint64_t(ts.tv_nsec);
#endif
}

// Split into whole seconds and the remainder so neither product overflows 64 bits
// (a QPC value times 1e9 would after ~10 days of uptime at 10 MHz).
uint64_t ClockToNs(Clock c, uint64_t raw)
{
#if defined(_WIN32)
    if (c == Clock::Qpc)
    {
        const uint64_t f = QpcFrequency();
        return (raw / f) * 1'000'000'000ull + (raw % f) * 1'000'000'000ull / f;
    }
#endif
    (void)c;
    return raw;
}

uint64_t NsToClock(Clock c, uint64_t ns)
{
#if defined(_WIN32)
    if (c == Clock::Qpc)
    {
        const uint64_t f = QpcFrequency();
        return (ns / 1'000'000'000ull) * f + (ns % 1'000'000'000ull) * f / 1'000'000'000ull;
    }
#endif
    (void)c;
    return ns;
}
} // namespace PresentPacing
