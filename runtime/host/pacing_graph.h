// The performance panel (F6, the settings menu's PERFORMANCE PANEL row, or CZ_PACING_GRAPH=1
// to start with it shown): the frame pacing graph, and under it what each part of the
// machine is doing (host/perf_stats.h).
//
// The graph is the interval between consecutive frames as the DISPLAY showed them, one bar per frame,
// over guide lines at 1, 2, 3... display refreshes. Pulled forward from story 4.1 of
// docs/display-and-frame-pacing-plan.md so pacing can be watched while it is built.
//
// WHY DISPLAY TIMES AND NOT PRESENT CALLS. Capped at 60 fps on a 144 Hz panel the game
// calls present every 16.7 ms like clockwork, and FIFO shows those frames for 2, 3, 2, 3
// refreshes (13.9 / 20.8 ms): judder. A graph of present CALLS would be a flat line over
// exactly the defect it exists to show. So the samples come from VK_KHR_present_wait (the
// moment a present completed on the display, gpu/vk_renderer.cpp's waiter thread). Where
// the device has no present_wait the graph falls back to present-call intervals and says
// CPU in its title, so it is never mistaken for the display's.
//
// Reading it: bar tops on one guide line = every frame held the same number of
// refreshes (smooth). Tops alternating between two lines = judder. Green bars held the
// most common hold of the window, red ones any other.
#pragma once

#include <cstdint>

namespace PacingGraph
{

enum class Source
{
    Cpu,       // interval between present calls
    Display,   // interval between present_wait completions
};

// Record one frame interval in milliseconds. Any thread.
void AddSample(double ms, Source src);

// CZ_PACING_LOG=<file>: the same samples the graph is fed, one line each, so a run can be
// judged offline with the graph's own rules (tools/title_bench.py reads it). Free when
// the variable is unset: one null-pointer check per call. Lines, space-separated:
//   P t_ms frame present_id draws cpu_ms refresh_hz cap_fps state
//       a present call (render thread). cpu_ms is the interval since the previous
//       present call, -1 on the first; present_id is 0 when present_wait is off.
//   D t_ms present_id ms
//       that present reaching the display (present_wait waiter): ms is the interval the
//       graph plots.
//   X t_ms present_id
//       the wait for that present timed out or failed: the interval chain restarts, and
//       the next D line's interval is measured from a later present.
// t_ms is a steady clock in milliseconds since the log opened. State is the engine's own
// state name (SpeedrunBlock_StateName), "?" when it is not known.
void LogPresent(uint64_t frame, uint64_t presentId, uint32_t draws, double cpuMs,
                int refreshHz, double capFps, const char* state);
void LogDisplay(uint64_t presentId, double ms);
void LogDisplayReset(uint64_t presentId);

bool Visible();
void Toggle();

// The panel's logical size; Render draws it at an integer `scale`. It has two parts of one
// width, the graph and the readings: one above the other, or side by side at one height.
constexpr int kPartW = 300;
constexpr int kGraphH = 128, kStatsH = 76;   // one above the other
constexpr int kWideH = 90;                   // side by side
constexpr int LogicalW(bool wide) { return wide ? 2 * kPartW : kPartW; }
constexpr int LogicalH(bool wide) { return wide ? kWideH : kGraphH + kStatsH; }

struct Info
{
    double refreshHz = 0.0;   // the window's display, 0 = unknown
    int capFps = 0;           // the frame cap in force, 0 = OFF
    bool wide = false;        // side by side
    int opacity = 100;        // of the background, in percent; everything on it is solid
};

// Draw the panel into `px` (w*h*4 bytes, row-major, straight alpha), `bgra` naming the byte order
// of the image it will be copied into. w, h are LogicalW, LogicalH times scale.
void Render(uint8_t* px, int w, int h, int scale, bool bgra, const Info& info);

}   // namespace PacingGraph
