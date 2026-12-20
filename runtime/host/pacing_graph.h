// The real-time frame pacing graph (F6, or CZ_PACING_GRAPH=1 to start with it shown):
// the interval between consecutive frames as the DISPLAY showed them, one bar per frame,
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

bool Visible();
void Toggle();

// The panel's logical size; Render draws it at an integer `scale`.
constexpr int kLogicalW = 300;
constexpr int kLogicalH = 128;

struct Info
{
    double refreshHz = 0.0;   // the window's display, 0 = unknown
    int capFps = 0;           // the frame cap in force, 0 = OFF
};

// Draw the panel into `px` (w*h*4 bytes, opaque, row-major), `bgra` naming the byte order
// of the image it will be copied into. w, h are kLogicalW*scale, kLogicalH*scale.
void Render(uint8_t* px, int w, int h, int scale, bool bgra, const Info& info);

}   // namespace PacingGraph
