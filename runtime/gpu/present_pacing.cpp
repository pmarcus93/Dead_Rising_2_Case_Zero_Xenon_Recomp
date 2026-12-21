#include "present_pacing.h"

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

uint64_t Scheduler::Next(const Policy& p, uint64_t anchorNs, uint64_t nowNs)
{
    if (p.mode == Mode::Off || !anchorNs)
        return 0;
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
