#pragma once
// REFRESH-AWARE FRAME CAPS: the caps a screen can show evenly, and the snap of a saved
// cap onto them. Pure arithmetic (no SDL, no Vulkan); host/window.cpp supplies the
// screen's exact refresh period and gpu/vd.cpp turns the result into a vblank period.
//
// WHY. A cap that does not divide the refresh rate cannot hold every frame on screen
// equally long: 60 fps on a 144 Hz panel holds 2 and 3 refreshes, 60 on 75 Hz holds 1,1,1,2
// (docs/present-pacing.md). Present pacing makes that cadence regular, but it stays
// uneven. A cap of refresh/n holds every frame exactly n refreshes. So the menus offer
// only those, from the refresh itself down to a 20 fps floor:
//   144 Hz -> 144, 72, 48, 36, 28.8, 24, 20.57     75 Hz -> 75, 37.5, 25
//   60 Hz  -> 60, 30, 20                            59.94 Hz -> 59.94, 29.97 (19.98 is
//                                                   under the floor)
// The saved value stays the whole number the player picked (fps_cap=29 for 28.8); on
// another screen it snaps to that screen's nearest divisor at runtime and the snap is
// logged, without the file being rewritten, so moving back restores the original cap.

#include <cstdint>
#include <string>
#include <vector>

namespace RefreshCaps
{
constexpr double kFloorFps = 20.0;

// The divisors n (1, 2, ...) whose cap refresh/n is at least the floor. Empty when the
// period is unknown (0).
std::vector<int> Divisors(uint64_t refreshNs);

// The cap in fps of divisor n.
double CapFps(uint64_t refreshNs, int n);

// The divisor whose cap is nearest `savedFps` (ties go to the lower cap, the one less
// likely to miss). 0 when the period is unknown or savedFps is 0 (OFF).
int Snap(int savedFps, uint64_t refreshNs);

// The vblank period for divisor n: the cap is TWO vblanks (the title's own present
// interval, gpu/vd.cpp), so half of n refreshes, rounded to the microsecond.
int VblankUs(uint64_t refreshNs, int n);

// What a player reads and what is saved: "28.8", "59.94", "144"; and round(fps).
std::string Label(double fps);
int SavedValue(double fps);

// THE MENU. Step a saved cap one rung (dir -1/+1) along OFF, then the lowest cap up to
// refresh/1 (the old ladder's direction), clamped at the ends or wrapped. The current
// rung is the saved value's snap, so a cap saved on another screen steps from where it
// lands here. With the refresh unknown the old fixed ladder (0 30 60 90 120 240 480).
int Step(int savedFps, uint64_t refreshNs, int dir, bool wrap);
// The text the menu shows for a saved cap on this screen: "OFF" is the caller's, so
// this returns "" for 0; else the snapped cap's label ("28.8").
std::string MenuLabel(int savedFps, uint64_t refreshNs);
} // namespace RefreshCaps
