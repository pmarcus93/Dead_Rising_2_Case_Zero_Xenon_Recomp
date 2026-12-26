// Checks runtime/gpu/present_pacing.cpp, the present-pacing scheduler, against a
// simulated FIFO display.
//
// WHY THIS EXISTS. The scheduler decides which refresh each capped frame is shown on,
// and its fractional mode (a cap that does not divide the refresh rate, such as 60 fps
// on 75 Hz) was written on a machine that has a 75 Hz display on only one of its two
// GPUs. The arithmetic must be right before any run is read: a wrong cadence on screen
// looks exactly like the judder the scheduler exists to remove. So this simulates the
// presentation engine and states the predicted cadence for each case as an assertion.
//
// THE MODEL. The CPU submits a frame every P (the cap) with optional jitter; the GPU
// finishes it G later. The display refreshes every R from a fixed phase. A FIFO engine
// shows a frame at the first refresh at or after max(its target, GPU finish) and after
// the previous frame's refresh. The renderer's anchor is a display time two frames old,
// as the real feedback lags. Unscheduled FIFO (target 0) is simulated too, as the
// control each scheduled case is compared with.
//
// Build and run (any C++17 compiler):
//   clang++ -std=c++17 -O2 -I runtime/gpu tools/present_pacing_test.cpp \
//       runtime/gpu/present_pacing.cpp -o present_pacing_test && ./present_pacing_test
// It prints each case's hold histogram and exits 1 on the first failed prediction.

#include "present_pacing.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace PresentPacing;

namespace
{
int g_failures = 0;

void Check(bool ok, const std::string& what)
{
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++g_failures;
}

struct Result
{
    std::vector<uint32_t> holds;     // refreshes each frame stayed on screen
    uint64_t rebases = 0;
    uint64_t maxLeadNs = 0;          // the largest target - submit time
    uint64_t missed = 0;             // frames shown later than their target
};

// Simulate `frames` frames. scheduled = false is unscheduled FIFO.
Result Simulate(double fps, double hz, bool scheduled, bool allowFractional,
                double jitterMs, double gpuMs, int frames, uint64_t phaseNs = 3'100'000)
{
    const uint64_t P = uint64_t(std::llround(1e9 / fps));
    const uint64_t R = uint64_t(std::llround(1e9 / hz));
    const Policy pol = Classify(P, R, allowFractional);
    Scheduler s;
    std::mt19937_64 rng(12345);
    std::uniform_real_distribution<double> jit(-jitterMs, jitterMs);
    std::vector<uint64_t> shown;
    Result out;
    uint64_t cpu = 50'000'000;   // the first submit, 50 ms in
    for (int i = 0; i < frames; ++i)
    {
        // Symmetric jitter: a frame can finish either side of where the cap put it.
        const uint64_t submit = uint64_t(int64_t(cpu) + int64_t(jit(rng) * 1e6));
        const uint64_t ready = submit + uint64_t(gpuMs * 1e6);
        const uint64_t anchor = shown.size() >= 2 ? shown[shown.size() - 2] : 0;
        const uint64_t target = scheduled ? s.Next(pol, anchor, submit) : 0;
        if (target && target > submit)
            out.maxLeadNs = std::max(out.maxLeadNs, target - submit);
        uint64_t earliest = std::max(target, ready);
        if (!shown.empty())
            earliest = std::max(earliest, shown.back() + R);
        // The first refresh at or after `earliest` on the display's own grid.
        const uint64_t n = earliest <= phaseNs ? 0 : (earliest - phaseNs + R - 1) / R;
        const uint64_t t = phaseNs + n * R;
        if (target && t > target + R / 2)
            ++out.missed;
        shown.push_back(t);
        cpu += P;
    }
    for (size_t i = 1; i < shown.size(); ++i)
        out.holds.push_back(uint32_t((shown[i] - shown[i - 1] + R / 2) / R));
    out.rebases = s.rebases;
    return out;
}

std::map<uint32_t, uint64_t> Hist(const std::vector<uint32_t>& h, size_t skip)
{
    std::map<uint32_t, uint64_t> m;
    for (size_t i = skip; i < h.size(); ++i)
        ++m[h[i]];
    return m;
}

void Print(const char* name, const Result& r, size_t skip)
{
    std::printf("  %-28s holds", name);
    for (auto [k, v] : Hist(r.holds, skip))
        std::printf(" %u:%llu", k, (unsigned long long)v);
    std::printf(" | rebases %llu, missed %llu, max lead %.2f ms\n",
                (unsigned long long)r.rebases, (unsigned long long)r.missed,
                double(r.maxLeadNs) / 1e6);
}

// The longest stretch over which the holds sum to something other than the ideal
// count of refreshes, rounded: a cadence that keeps its pattern never strays more than
// one refresh from n * ratio over any window.
bool PatternHolds(const std::vector<uint32_t>& h, size_t skip, double ratio, int window)
{
    for (size_t i = skip; i + window <= h.size(); ++i)
    {
        uint64_t sum = 0;
        for (int j = 0; j < window; ++j)
            sum += h[i + j];
        if (std::fabs(double(sum) - ratio * window) > 1.0 + 1e-9)
            return false;
    }
    return true;
}

// Frames whose hold differs from the hold one pattern length earlier. A deterministic
// cadence repeats exactly (60 fps on 75 Hz: every 4 frames), so a scheduled run should
// have almost none; FIFO under jitter rotates its pattern at random, which is the uneven
// motion a fractional ratio shows even when every hold is 1 or 2.
uint64_t PatternBreaks(const std::vector<uint32_t>& h, size_t skip, size_t period)
{
    uint64_t n = 0;
    for (size_t i = skip + period; i < h.size(); ++i)
        n += h[i] != h[i - period];
    return n;
}

void ClassifyCases()
{
    std::printf("Classify\n");
    auto ns = [](double v) { return uint64_t(std::llround(1e9 / v)); };
    Check(Classify(ns(60), ns(120), true).mode == Mode::Whole &&
              Classify(ns(60), ns(120), true).k == 2,
          "60 fps on 120 Hz is WHOLE, k = 2");
    Check(Classify(ns(59.94), ns(119.88), true).k == 2, "59.94 on 119.88 Hz is k = 2");
    Check(Classify(ns(30), ns(60), true).k == 2, "30 fps on 60 Hz is k = 2");
    Check(Classify(ns(30), ns(144), true).mode == Mode::Fractional,
          "30 fps on 144 Hz (4.8) is FRACTIONAL");
    Check(Classify(ns(60), ns(75), true).mode == Mode::Fractional,
          "60 fps on 75 Hz (1.25) is FRACTIONAL");
    Check(Classify(ns(60), ns(75), false).mode == Mode::Off,
          "60 fps on 75 Hz with fractional off stands down");
    Check(Classify(ns(60), ns(60), true).mode == Mode::Off, "60 fps on 60 Hz is OFF");
    Check(Classify(ns(60), ns(59.94), true).mode == Mode::Off,
          "60 fps on 59.94 Hz is OFF (at the refresh rate)");
    Check(Classify(ns(500), ns(144), true).mode == Mode::Off, "uncapped is OFF");
    Check(Classify(16'000'000, ns(120), true).mode == Mode::Fractional,
          "CZ_FPS_CAP=60's 16 ms (62.5 fps) on 120 Hz is FRACTIONAL (4.2% off 2)");
    Check(Classify(ns(60), 0, true).mode == Mode::Off, "no refresh period is OFF");
}

void CadenceCases()
{
    const int N = 4000;
    const size_t skip = 20;   // the first frames anchor the chain

    std::printf("60 fps on 120 Hz (whole, k = 2), 2 ms submit jitter, GPU 6 ms\n");
    {
        Result s = Simulate(60, 120, true, true, 2.0, 6.0, N);
        Result f = Simulate(60, 120, false, true, 2.0, 6.0, N);
        Print("scheduled", s, skip);
        Print("FIFO (control)", f, skip);
        auto h = Hist(s.holds, skip);
        Check(h.size() == 1 && h.count(2), "scheduled: every frame held exactly 2");
        Check(s.maxLeadNs <= 2 * 16'666'667ull + 8'333'334ull,
              "scheduled: target never more than 2 frames + 1 refresh ahead");
    }

    std::printf("60 fps on 75 Hz (fractional, 4 frames per 5 refreshes)\n");
    {
        Result s = Simulate(60, 75, true, true, 2.0, 6.0, N);
        Result f = Simulate(60, 75, false, true, 2.0, 6.0, N);
        Result off = Simulate(60, 75, true, false, 2.0, 6.0, N);
        Print("scheduled", s, skip);
        Print("FIFO (control)", f, skip);
        Print("fractional off (control)", off, skip);
        auto h = Hist(s.holds, skip);
        Check(h.size() == 2 && h.count(1) && h.count(2), "scheduled: holds are only 1 and 2");
        Check(h[1] == 3 * h[2] || h[1] + 3 == 3 * h[2] || h[1] == 3 * h[2] + 3 ||
                  std::llabs(int64_t(h[1]) - int64_t(3 * h[2])) <= 3,
              "scheduled: three 1-holds per 2-hold (4 frames per 5 refreshes)");
        Check(PatternHolds(s.holds, skip, 1.25, 4) && PatternHolds(s.holds, skip, 1.25, 8),
              "scheduled: every 4 and 8 frames span 5 and 10 refreshes, +-1 (no drift)");
        Check(s.rebases <= 2, "scheduled: no rebases after the first");
        const uint64_t bs = PatternBreaks(s.holds, skip, 4);
        const uint64_t bf = PatternBreaks(f.holds, skip, 4);
        std::printf("  pattern breaks (hold != hold 4 frames earlier): scheduled %llu, "
                    "FIFO %llu\n", (unsigned long long)bs, (unsigned long long)bf);
        Check(bs == 0, "scheduled: the 4-frame pattern repeats exactly");
        Check(bf > 100, "FIFO control rotates its pattern under the same jitter "
                        "(the simulation can fail)");
    }

    std::printf("60 fps on 144 Hz (fractional, 5 frames per 12 refreshes)\n");
    {
        Result s = Simulate(60, 144, true, true, 2.0, 6.0, N);
        Result f = Simulate(60, 144, false, true, 2.0, 6.0, N);
        Print("scheduled", s, skip);
        Print("FIFO (control)", f, skip);
        auto h = Hist(s.holds, skip);
        Check(h.size() == 2 && h.count(2) && h.count(3), "scheduled: holds are only 2 and 3");
        Check(PatternHolds(s.holds, skip, 2.4, 5), "scheduled: every 5 frames span 12 +-1");
        const uint64_t bs = PatternBreaks(s.holds, skip, 5);
        const uint64_t bf = PatternBreaks(f.holds, skip, 5);
        std::printf("  pattern breaks (period 5): scheduled %llu, FIFO %llu\n",
                    (unsigned long long)bs, (unsigned long long)bf);
        Check(bs == 0 && bf > 100, "scheduled repeats exactly; FIFO does not");
    }

    std::printf("59.94 fps cap on a 119.88 Hz panel and 60 on 74.97 Hz\n");
    {
        Result a = Simulate(59.94, 119.88, true, true, 2.0, 6.0, N);
        Print("59.94 on 119.88", a, skip);
        auto h = Hist(a.holds, skip);
        Check(h.size() == 1 && h.count(2), "59.94 on 119.88: every frame held 2");
        Result b = Simulate(60, 74.97, true, true, 2.0, 6.0, N);
        Print("60 on 74.97", b, skip);
        Check(PatternHolds(b.holds, skip, 74.97 / 60.0, 8),
              "60 on 74.97: the 8-frame window stays within a refresh of the ideal");
    }

    std::printf("62.5 fps (CZ_FPS_CAP=60's 16 ms) on 120 Hz\n");
    {
        Result s = Simulate(62.5, 120, true, true, 1.0, 6.0, N);
        Print("scheduled", s, skip);
        auto h = Hist(s.holds, skip);
        Check(h.count(2) && h.count(1) && h.size() == 2 && h[2] > 10 * h[1],
              "holds 2 with a 1 about every 12-13 frames (120/62.5 = 1.92)");
    }

    std::printf("A frame late on the GPU (one 30 ms frame every 300)\n");
    {
        // A slow frame must cost one slip and a rebase, not a lasting loss of cadence.
        const uint64_t P = uint64_t(std::llround(1e9 / 60));
        const uint64_t R = uint64_t(std::llround(1e9 / 120));
        const Policy pol = Classify(P, R, true);
        Scheduler s;
        std::vector<uint64_t> shown;
        uint64_t cpu = 50'000'000;
        const uint64_t phase = 1'000'000;
        for (int i = 0; i < 3000; ++i)
        {
            const uint64_t extra = (i % 300 == 150) ? 30'000'000 : 0;
            const uint64_t submit = cpu + extra;
            const uint64_t anchor = shown.size() >= 2 ? shown[shown.size() - 2] : 0;
            const uint64_t target = s.Next(pol, anchor, submit);
            uint64_t earliest = std::max(target, submit + 6'000'000);
            if (!shown.empty())
                earliest = std::max(earliest, shown.back() + R);
            const uint64_t n = (earliest - phase + R - 1) / R;
            shown.push_back(phase + n * R);
            cpu = submit + P;
        }
        uint64_t off = 0;
        for (size_t i = 21; i < shown.size(); ++i)
            off += ((shown[i] - shown[i - 1] + R / 2) / R) != 2;
        std::printf("  frames not held 2: %llu of %zu, rebases %llu\n",
                    (unsigned long long)off, shown.size() - 21,
                    (unsigned long long)s.rebases);
        Check(off <= 2 * 10, "each slow frame disturbs at most 2 holds");
    }
}
// The relative form (HoldCadence): each frame asks to be shown (holds - 1/2) refreshes
// after the previous one reached the display; the engine shows it at the first refresh
// at or after that, or when it is ready if later.
Result SimulateRelative(double fps, double hz, double jitterMs, double gpuMs, int frames)
{
    const uint64_t P = uint64_t(std::llround(1e9 / fps));
    const uint64_t R = uint64_t(std::llround(1e9 / hz));
    const Policy pol = Classify(P, R, true);
    HoldCadence c;
    std::mt19937_64 rng(777);
    std::uniform_real_distribution<double> jit(-jitterMs, jitterMs);
    std::vector<uint64_t> shown;
    Result out;
    uint64_t cpu = 50'000'000;
    const uint64_t phase = 2'300'000;
    for (int i = 0; i < frames; ++i)
    {
        const uint64_t submit = uint64_t(int64_t(cpu) + int64_t(jit(rng) * 1e6));
        const uint64_t ready = submit + uint64_t(gpuMs * 1e6);
        const uint32_t h = c.Next(pol);
        uint64_t earliest = ready;
        if (!shown.empty())
            earliest = std::max(earliest, h ? shown.back() + h * R - R / 2 : shown.back() + R);
        const uint64_t n = earliest <= phase ? 0 : (earliest - phase + R - 1) / R;
        shown.push_back(phase + n * R);
        cpu += P;
    }
    for (size_t i = 1; i < shown.size(); ++i)
        out.holds.push_back(uint32_t((shown[i] - shown[i - 1] + R / 2) / R));
    return out;
}

void RelativeCases()
{
    const int N = 4000;
    const size_t skip = 20;
    std::printf("Relative form (HoldCadence), 2 ms jitter, GPU 6 ms\n");
    {
        Result r = SimulateRelative(60, 120, 2.0, 6.0, N);
        Print("60 on 120", r, skip);
        auto h = Hist(r.holds, skip);
        Check(h.size() == 1 && h.count(2), "60 on 120: every frame held 2");
    }
    {
        Result r = SimulateRelative(60, 75, 2.0, 6.0, N);
        Print("60 on 75", r, skip);
        Check(PatternBreaks(r.holds, skip, 4) == 0 && PatternHolds(r.holds, skip, 1.25, 4),
              "60 on 75: 1,1,1,2 repeating exactly");
    }
    {
        Result r = SimulateRelative(60, 144, 2.0, 6.0, N);
        Print("60 on 144", r, skip);
        Check(PatternBreaks(r.holds, skip, 5) == 0, "60 on 144: period-5 pattern exactly");
    }
    {
        // The cadence's sum: 4 frames of 60 fps on 75 Hz are exactly 5 refreshes.
        HoldCadence c;
        const Policy pol = Classify(16'666'667, 13'333'333, true);
        uint64_t sum = 0;
        for (int i = 0; i < 400; ++i)
            sum += c.Next(pol);
        Check(sum == 500, "HoldCadence: 400 frames of 60 on 75 Hz hold 500 refreshes");
    }
}

// THE DELAY THE PACING ADDS (2026-12-25), the cost the cadence cases above cannot see: a
// schedule two frames ahead of the display is perfectly even and feels slow. Each arm is
// compared with unscheduled FIFO on the same submits, with a 1.5-frame CPU hitch every
// 1,500 frames (what used to leave a queue behind) and the cap's timer `ppm` off the
// display's clock. `low` is the LeadControl, false the control (the old limits).
struct Delay
{
    double addedMs = 0;       // mean display time later than FIFO's
    double uneven = 0;        // share of holds that are not the cadence's (whole ratios)
    double fifoUneven = 0;
};

Delay SimulateDelay(double fps, double hz, bool relative, bool low, double ppm,
                    double jitterMs, double gpuMs)
{
    const uint64_t P = uint64_t(std::llround(1e9 / fps));
    const uint64_t R = uint64_t(std::llround(1e9 / hz));
    const Policy pol = Classify(P, R, true);
    const int N = 9000, seeds = 8;
    double added = 0;
    uint64_t n = 0, odd = 0, fifoOdd = 0;
    for (int seed = 0; seed < seeds; ++seed)
    {
        std::mt19937_64 rng(seed + 1);
        std::normal_distribution<double> jit(0, jitterMs * 1e6);
        Scheduler s;
        HoldCadence c;
        LeadControl lead;
        std::vector<uint64_t> shown, fifo;
        std::vector<uint32_t> asked;
        std::vector<uint64_t> targets;
        size_t judged = 0;
        const double base = 1e9 + double(R) * seed / seeds;
        auto grid = [&](uint64_t t) { return (t + R - 1) / R * R; };
        for (int i = 0; i < N; ++i)
        {
            double at = base + i * double(P) * (1 + ppm * 1e-6) + jit(rng);
            if (i % 1500 == 700)
                at += 1.5 * double(P);
            const uint64_t now = uint64_t(at);
            // Ready some 4.6 ms after its GPU time alone says, as measured on an M4 Pro
            // (encode, upscale, hand-off). The scheduler is told only the GPU time.
            const uint64_t ready = now + uint64_t((gpuMs + 4.6) * 1e6);
            fifo.push_back(std::max(grid(ready), fifo.empty() ? 0 : fifo.back() + R));
            // What the display has shown by now, which is all the renderer can know.
            size_t done = shown.size();
            while (done && shown[done - 1] > now)
                --done;
            lead.NoteGpu(uint64_t(gpuMs * 1e6));
            uint64_t earliest = ready, target = 0;
            uint32_t holds = 0;
            if (!relative)
            {
                for (; judged < done; ++judged)
                    if (targets[judged])
                        lead.NoteShown(LateOnDisplay(shown[judged], targets[judged], pol), pol);
                target = s.Next(pol, done ? shown[done - 1] : 0, now, low ? &lead : nullptr);
                earliest = std::max(earliest, target);
            }
            else
            {
                holds = c.Next(pol);
                const size_t waiting = shown.size() - done;
                if (waiting >= 2)
                    holds = 0;                      // the renderer's catch-up
                else if (low && done)
                {
                    uint64_t show = shown[done - 1] + holds * R;
                    for (size_t j = done; j < shown.size(); ++j)
                        show += (asked[j] ? asked[j] : 1) * R;
                    const int64_t slack = int64_t(show - now) - int64_t(lead.LeadNs(pol));
                    if (slack < 0 && lead.sincePull != UINT32_MAX)
                        lead.NotePush();
                    if (lead.Pull(slack, pol) && holds >= 2)
                    {
                        --holds;
                        lead.sincePull = 0;
                    }
                }
                if (holds && !shown.empty())
                    earliest = std::max(earliest, shown.back() + holds * R - R / 2);
            }
            // The target is ON a refresh: accept it a hair early, as the engine does.
            uint64_t t = grid(earliest - std::min<uint64_t>(earliest, 1000));
            if (!shown.empty())
                t = std::max(t, shown.back() + R);
            shown.push_back(t);
            asked.push_back(holds);
            targets.push_back(target);
        }
        for (int i = 100; i < N; ++i)
        {
            added += (double(shown[i]) - double(fifo[i])) / 1e6;
            odd += (shown[i] - shown[i - 1] + R / 2) / R != pol.k;
            fifoOdd += (fifo[i] - fifo[i - 1] + R / 2) / R != pol.k;
            ++n;
        }
    }
    return { added / double(n), double(odd) / double(n), double(fifoOdd) / double(n) };
}

// A PANEL THAT CAN SHOW A FRAME ON HALF A REFRESH (a 120 Hz ProMotion Mac after VSync was
// switched off and on, 2026-12-25): it shows each frame half a refresh after its target, so
// the measured grid moves with the targets. A schedule re-aligned to the last display time
// every frame then chases itself: 3.5, 4 and 5 refreshes a frame from perfectly even submits.
void HalfStepCases()
{
    std::printf("30 fps on a 120 Hz panel with half-refresh steps\n");
    const uint64_t P = 33'333'333, R = 8'333'333, H = R / 2;
    const Policy pol = Classify(P, R, true);
    std::mt19937_64 rng(5);
    std::normal_distribution<double> jit(0, 0.3e6);
    Scheduler s;
    LeadControl lead;
    std::vector<uint64_t> shown, targets;
    size_t judged = 0, uneven = 0;
    uint64_t latesAtStart = 0;   // the unsettled start is allowed to be late
    const int N = 3000;
    for (int i = 0; i < N; ++i)
    {
        const uint64_t now = uint64_t(1e9 + i * double(P) + jit(rng));
        size_t done = shown.size();
        while (done && shown[done - 1] > now)
            --done;
        for (; judged < done; ++judged)
            if (targets[judged])
                lead.NoteShown(LateOnDisplay(shown[judged], targets[judged], pol), pol);
        lead.NoteGpu(14'000'000);
        const uint64_t target = s.Next(pol, done ? shown[done - 1] : 0, now, &lead);
        const uint64_t at = std::max(target ? target + H : 0, now + 18'600'000);
        uint64_t t = (at + H / 2) / H * H;              // the nearest half step
        if (i < 60 && i % 3 == 0)
            t += H;                                     // the unsettled start
        if (!shown.empty())
            t = std::max(t, shown.back() + R);
        if (i == 300)
            latesAtStart = lead.lates;
        if (i > 300)
            uneven += (t - shown.back() + H / 2) / H != 8;
        shown.push_back(t);
        targets.push_back(target);
    }
    std::printf("  uneven %zu of %d, rebases %llu, late after the start %llu\n", uneven, N - 301,
                (unsigned long long)s.rebases,
                (unsigned long long)(lead.lates - latesAtStart));
    Check(uneven < size_t(N / 100), "99% of frames held 4 refreshes");
    Check(lead.lates == latesAtStart, "a constant half refresh is not a late frame");
}

// A TARGET EXACTLY ON A REFRESH IS A COIN FLIP. The engine shows a frame at the first refresh
// at or after its target, and the refresh wobbles by microseconds: half the time it falls just
// before the target and the frame waits for the next one (seen in play, 2026-12-25: 3 and 5
// refreshes from frames that were ready 15 ms early).
void EdgeCases()
{
    std::printf("30 fps on 120 Hz, the refresh wobbling by 20 us\n");
    const uint64_t P = 33'333'333, R = 8'333'333;
    const Policy pol = Classify(P, R, true);
    std::mt19937_64 rng(9);
    std::normal_distribution<double> jit(0, 0.1e6), wobble(0, 20e3);
    Scheduler s;
    LeadControl lead;
    std::vector<uint64_t> shown;
    size_t uneven = 0;
    const int N = 3000;
    for (int i = 0; i < N; ++i)
    {
        const uint64_t now = uint64_t(1e9 + i * double(P) + jit(rng));
        size_t done = shown.size();
        while (done && shown[done - 1] > now)
            --done;
        lead.NoteGpu(8'000'000);
        const uint64_t target = s.Next(pol, done ? shown[done - 1] : 0, now, &lead);
        const uint64_t at = std::max(target, now + 12'600'000);
        uint64_t n = at / R;
        uint64_t t = 0;
        while ((t = uint64_t(double(n * R) + wobble(rng))) < at)
            ++n;
        if (i > 300)
            uneven += (t - shown.back() + R / 2) / R != 4;
        shown.push_back(t);
    }
    std::printf("  uneven %zu of %d\n", uneven, N - 301);
    Check(uneven < size_t(N / 100), "99% of frames held 4 refreshes");
}

void LeadCases()
{
    std::printf("LeadControl's margin\n");
    const Policy pol = Classify(33'333'333, 8'333'333, true);
    LeadControl one;
    for (int i = 0; i < 3000; ++i)
        one.NoteShown(i >= 1000 && i < 1004, pol);
    Check(one.extraNs == 0, "one hitch (4 late frames in a row) adds no margin");
    LeadControl all;
    for (int i = 0; i < 3000; ++i)
        all.NoteShown(i >= 20, pol);
    Check(all.extraNs == 0, "a compositor that shows every frame late adds none either");
    LeadControl often;
    for (int i = 0; i < 1000; ++i)
        often.NoteShown(i % 50 == 0, pol);
    Check(often.extraNs >= 8'333'333, "a frame late every 50 raises it");
}

void DelayCases()
{
    std::printf("Delay added over FIFO (8 ms GPU + 4.6 ms overhead, 1 ms jitter, a hitch every 1,500 frames)\n");
    for (double hz : { 60.0, 120.0 })
        for (bool relative : { false, true })
        {
            Delay sum[2];
            for (double ppm : { -300.0, 0.0, 300.0 })
                for (int low = 0; low < 2; ++low)
                {
                    const Delay d = SimulateDelay(30, hz, relative, low, ppm, 1.0, 8.0);
                    std::printf("  30 on %3.0f %s %s drift %+4.0f ppm: +%5.1f ms, uneven "
                                "%.2f%% (FIFO %.2f%%)\n",
                                hz, relative ? "relative" : "absolute",
                                low ? "low latency" : "control    ", ppm, d.addedMs,
                                d.uneven * 100, d.fifoUneven * 100);
                    sum[low].addedMs += d.addedMs / 3;
                    sum[low].uneven = std::max(sum[low].uneven, d.uneven);
                    sum[low].fifoUneven += d.fifoUneven / 3;
                }
            Check(sum[1].addedMs < sum[0].addedMs / 2,
                  "low latency adds less than half the control's delay");
            Check(sum[1].uneven < 0.01, "and still holds 99% of frames evenly");
        }
}
} // namespace

int main()
{
    ClassifyCases();
    CadenceCases();
    RelativeCases();
    LeadCases();
    HalfStepCases();
    EdgeCases();
    DelayCases();
    std::printf(g_failures ? "\n%d FAILED\n" : "\nall predictions held\n", g_failures);
    return g_failures ? 1 : 0;
}
