// Checks runtime/host/refresh_caps.cpp, the refresh-aware frame caps.
//
// WHY THIS EXISTS. The cap menus offer only refresh/n and a saved cap snaps to the
// nearest one at runtime; a wrong rung list or snap would put the game back on an
// uneven cadence while the menu claims an even one. Each case below is a prediction.
//
// Build: the CMake target refresh_caps_test, or
//   clang++ -std=c++17 -I runtime/host tools/refresh_caps_test.cpp runtime/host/refresh_caps.cpp
// Exit 1 on the first failed prediction.

#include "refresh_caps.h"

#include <cmath>
#include <cstdio>
#include <string>

using namespace RefreshCaps;

static int g_fail = 0;

static void Check(bool ok, const std::string& what)
{
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    g_fail += !ok;
}

static uint64_t Ns(double hz) { return uint64_t(std::llround(1e9 / hz)); }

static std::string Rungs(double hz)
{
    std::string s;
    for (int n : Divisors(Ns(hz)))
        s += (s.empty() ? "" : " ") + Label(CapFps(Ns(hz), n));
    return s;
}

int main()
{
    std::printf("Divisors (20 fps floor)\n");
    Check(Rungs(144) == "144 72 48 36 28.8 24 20.57", "144 Hz: " + Rungs(144));
    Check(Rungs(75) == "75 37.5 25", "75 Hz: " + Rungs(75));
    Check(Rungs(60) == "60 30 20", "60 Hz: " + Rungs(60));
    Check(Rungs(59.94) == "59.94 29.97", "59.94 Hz: " + Rungs(59.94));
    Check(Rungs(119.88) == "119.88 59.94 39.96 29.97 23.98 19.98" ||
              Rungs(119.88) == "119.88 59.94 39.96 29.97 23.98",
          "119.88 Hz: " + Rungs(119.88));
    Check(Rungs(143.86).rfind("143.86 71.93", 0) == 0, "143.86 Hz: " + Rungs(143.86));
    Check(Divisors(0).empty(), "unknown refresh: no rungs");

    std::printf("Snap (nearest; ties to the lower cap)\n");
    Check(Snap(60, Ns(144)) == 3, "60 on 144 Hz -> 48 (a tie between 72 and 48)");
    Check(Snap(30, Ns(75)) == 3, "30 on 75 Hz -> 25");
    Check(Snap(60, Ns(59.94)) == 1, "60 on 59.94 Hz -> 59.94");
    Check(Snap(29, Ns(144)) == 5, "29 (saved for 28.8) on 144 Hz -> 28.8");
    Check(Snap(38, Ns(75)) == 2, "38 (saved for 37.5) on 75 Hz -> 37.5");
    Check(Snap(480, Ns(144)) == 1, "480 on 144 Hz -> 144");
    Check(Snap(0, Ns(144)) == 0, "OFF stays OFF");

    std::printf("Saved values round-trip\n");
    for (double hz : { 144.0, 75.0, 60.0, 59.94, 119.88, 143.86 })
        for (int n : Divisors(Ns(hz)))
            if (Snap(SavedValue(CapFps(Ns(hz), n)), Ns(hz)) != n)
                Check(false, "round trip " + Label(hz) + " Hz /" + std::to_string(n));
    Check(true, "every rung's saved value snaps back to itself");

    std::printf("Vblank period (two vblanks a frame)\n");
    Check(VblankUs(Ns(144), 2) == 6944, "144 Hz /2 (72 fps): 6944 us");
    Check(VblankUs(Ns(60), 1) == 8333, "60 Hz /1: 8333 us");

    std::printf("Menu\n");
    Check(Step(0, Ns(144), +1, false) == 21, "OFF -> 21 (20.57) on 144 Hz");
    Check(Step(144, Ns(144), +1, false) == 144, "144 clamps at the top");
    Check(Step(144, Ns(144), +1, true) == 0, "144 wraps to OFF in the launcher");
    Check(Step(60, Ns(144), +1, false) == 72, "60 (snaps to 48) -> 72");
    Check(Step(60, 0, +1, false) == 90, "unknown refresh: the old ladder");
    Check(MenuLabel(29, Ns(144)) == "28.8", "29 reads 28.8 on 144 Hz");

    std::printf(g_fail ? "\n%d FAILED\n" : "\nall predictions held\n", g_fail);
    return g_fail ? 1 : 0;
}
