// What the performance panel shows under the pacing graph (host/pacing_graph.h): how much of
// each frame the busiest threads and the GPU work, the whole process's CPU load, its memory
// and, on Apple systems, the system's word for its temperature.
//
// WHY IT EXISTS. "The game is slow here" has a different fix for each part that can be the
// slow one, and until now telling them apart took a log, an environment variable and a
// computer. These are the numbers to read in the place where it is slow, on any machine.
//
// HOW TO READ IT. The four threads and the GPU work at the same time, so their times do not
// add up to the frame. A part that is busy for nearly the whole frame is what holds it back.
// When none is, they are waiting for each other or for the frame cap.
//
// GPU is the time the GPU spent on this game's frames, from the frame's own timestamps, over
// the time that passed. It is not the system's utilisation figure: other programs are not in
// it, and a GPU that lowers its clock when it has time to spare reads busier than it could be.
#pragma once

#include <cstdint>

namespace PerfStats
{

enum Part { GameMain, GameDraw, Commands, Renderer, Gpu, kParts };

struct Snapshot
{
    bool ready = false;        // false until one whole window has been measured
    double frameMs = 0.0;      // mean over the window
    double ms[kParts] = {};    // busy per frame; -1 = not available here
    double cpuPercent = -1.0;  // of all logical cores
    int cores = 0;
    double memoryMb = -1.0;    // what the system counts against the process
    const char* heat = nullptr;    // nominal, fair, serious, critical; null = not told here
    bool lowPower = false;
    double panelMs = -1.0;     // what drawing the panel costs the renderer thread, per frame
};

// Once per presented frame, on the thread that calls the renderer: its own CPU clock is one
// of the readings. `gpuNs` is the GPU time of the latest finished frame. Everything else is
// read about once a second.
void Frame(uint64_t gpuNs);
// What the last panel took to draw.
void PanelCost(double ms);
Snapshot Read();

}   // namespace PerfStats
