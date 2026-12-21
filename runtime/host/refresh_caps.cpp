#include "refresh_caps.h"

#include <cmath>
#include <cstdio>

namespace RefreshCaps
{
double CapFps(uint64_t refreshNs, int n)
{
    return refreshNs && n > 0 ? 1e9 / (double(refreshNs) * n) : 0.0;
}

std::vector<int> Divisors(uint64_t refreshNs)
{
    std::vector<int> out;
    if (!refreshNs)
        return out;
    // 1e-6 of slack: 60 Hz / 3 is exactly the floor and must stay in.
    for (int n = 1; n <= 64 && CapFps(refreshNs, n) >= kFloorFps - 1e-6; ++n)
        out.push_back(n);
    return out;
}

int Snap(int savedFps, uint64_t refreshNs)
{
    if (savedFps <= 0 || !refreshNs)
        return 0;
    int best = 0;
    double bestD = 1e30;
    for (int n : Divisors(refreshNs))
    {
        const double d = std::fabs(CapFps(refreshNs, n) - savedFps);
        // Divisors run from the highest cap down, so ">=" hands a tie to the lower cap.
        if (d <= bestD + 1e-9)
        {
            best = n;
            bestD = d;
        }
    }
    return best;
}

int VblankUs(uint64_t refreshNs, int n)
{
    return int(std::llround(double(refreshNs) * n / 2000.0));
}

std::string Label(double fps)
{
    char buf[16];
    if (std::fabs(fps - std::round(fps)) < 0.005)
        snprintf(buf, sizeof buf, "%d", int(std::lround(fps)));
    else
    {
        snprintf(buf, sizeof buf, "%.2f", fps);
        // "28.80" -> "28.8"
        std::string s = buf;
        while (!s.empty() && s.back() == '0')
            s.pop_back();
        return s;
    }
    return buf;
}

int SavedValue(double fps)
{
    return int(std::lround(fps));
}

int Step(int savedFps, uint64_t refreshNs, int dir, bool wrap)
{
    std::vector<int> rungs{ 0 };
    int at = 0;
    if (refreshNs)
    {
        // OFF, then the LOWEST cap up to the refresh itself (144 Hz: OFF 21 24 29 36 48
        // 72 144), the direction the old ladder ran: "right" means more frames.
        const int cur = Snap(savedFps, refreshNs);
        const std::vector<int> divs = Divisors(refreshNs);
        for (auto it = divs.rbegin(); it != divs.rend(); ++it)
        {
            if (*it == cur)
                at = int(rungs.size());
            rungs.push_back(SavedValue(CapFps(refreshNs, *it)));
        }
    }
    else
    {
        static const int kOld[] = { 30, 60, 90, 120, 240, 480 };
        for (int v : kOld)
        {
            if (v == savedFps)
                at = int(rungs.size());
            rungs.push_back(v);
        }
    }
    const int count = int(rungs.size());
    int next = at + dir;
    if (wrap)
        next = (next % count + count) % count;
    else
        next = next < 0 ? 0 : next >= count ? count - 1 : next;
    return rungs[next];
}

std::string MenuLabel(int savedFps, uint64_t refreshNs)
{
    if (savedFps <= 0)
        return "";
    const int n = Snap(savedFps, refreshNs);
    if (!n)
        return Label(savedFps);
    return Label(CapFps(refreshNs, n));
}
} // namespace RefreshCaps
