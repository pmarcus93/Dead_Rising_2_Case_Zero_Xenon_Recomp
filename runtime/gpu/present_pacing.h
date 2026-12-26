#pragma once
// PRESENT PACING: which refresh each frame is shown on, as pure arithmetic.
//
// The frame cap (gpu/vd.cpp) is a CPU timer that knows nothing about the display, so
// under FIFO a capped frame is shown at the first refresh after its GPU work ends, and
// frames that end near a refresh boundary land either side of it. A presentation
// engine that takes a target time (VK_EXT_present_timing's targetTime,
// VK_GOOGLE_display_timing's desiredPresentTime) lets the renderer name the refresh
// instead. This file decides those targets. It holds no Vulkan and no clock: the
// renderer (vk_renderer.cpp, Pace_*) supplies the refresh period, a measured display
// time on the refresh grid (the anchor) and "now" on the same clock, and gets back a
// target on that clock, or 0 for "as soon as possible". tools/present_pacing_test.cpp
// checks it.
//
// THE POLICY. P is the cap's frame period, R the refresh period, ratio = P / R.
//   ratio < 1.02            OFF: the cap is at or above the refresh rate (or there is
//                           no cap), so FIFO already shows every frame on the next
//                           refresh and a target could only add latency.
//   |P - kR| <= 3% of P,    WHOLE: every frame is held exactly k refreshes. A chain of
//   k = round(ratio) >= 2   targets kR apart. This is the macOS rule unchanged (60 fps
//                           on 120 Hz: k = 2).
//   anything else           FRACTIONAL: the cap does not divide the refresh rate, so no
//                           cadence holds every frame equally long. 60 fps on 75 Hz is
//                           4 frames per 5 refreshes: holds 1,1,1,2 in some rotation,
//                           repeating every 4 frames. The scheduler keeps the exact
//                           ideal time of each frame (anchor + n*P, no rounding carried
//                           forward) and targets the first refresh at or after it, so
//                           the error never accumulates and the pattern never drifts.
//                           Unscheduled FIFO produces the same average but lets each
//                           frame fall either side of its refresh by luck.
//
// THE CHAIN IS REBASED, with hysteresis, only when it stops fitting the frames: an
// ideal time less than half a frame after "now" (the frame is being submitted now; its
// GPU work would miss it) or more than two frames ahead (latency nobody asked for).
// The rebase picks the first refresh at least 3/4 of a frame ahead, mid-way between the
// two limits, so it does not flip straight back. A target is never earlier than one
// refresh after the previous target: presents are shown in order, and an earlier target
// would only ask for a refresh the previous frame already holds.
//
// LOW LATENCY (2026-12-25, LeadControl below; CZ_VK_PACE_LOW_LATENCY=0 is the control).
// The limits above are shares of the FRAME, so the wait they add grows as the cap drops:
// up to two frames ahead is 67 ms at 30 fps, for a frame the GPU finished in 8. The
// relative form was worse: every frame is held k refreshes and frames arrive once per k,
// so a queue formed by one hitch never drained. With a LeadControl the limits come from
// what the frame NEEDS (its GPU time plus a margin learnt from late frames), and a frame
// that keeps arriving more than a refresh early moves the whole chain one refresh earlier.

#include <cstdint>

namespace PresentPacing
{
enum class Mode
{
    Off,
    Whole,
    Fractional,
};

struct Policy
{
    Mode mode = Mode::Off;
    uint64_t frameNs = 0;    // P, the cap's frame period
    uint64_t refreshNs = 0;  // R
    uint64_t periodNs = 0;   // WHOLE: kR. FRACTIONAL: P. OFF: 0
    uint32_t k = 0;          // WHOLE: refreshes per frame
    const char* reason = ""; // why OFF, or a short description of the mode
};

// allowFractional = false is the control arm (CZ_VK_PACE_FRACTIONAL=0): a ratio that is
// not a whole number of refreshes stands down, as the pre-2026-12-21 macOS code did.
Policy Classify(uint64_t frameNs, uint64_t refreshNs, bool allowFractional);

// How far ahead of the submit a frame must be scheduled, and when the schedule sits
// needlessly far ahead. Shared by the absolute and the relative form.
struct LeadControl
{
    uint64_t gpuPeakNs = 0;     // recent peak GPU time, decaying by 1/64 a frame
    uint64_t extraNs = 0;       // learnt margin: up on a late frame, slowly down after
    uint32_t onTime = 0;        // on-time frames since extraNs last moved
    uint32_t lateRun = 0;       // consecutive late frames
    uint32_t sinceLate = 300;   // frames since the last separate late one
    bool lastLate = false;
    int64_t minSlackNs = INT64_MAX;  // least slack seen in the current window
    uint32_t seen = 0, window = 30;  // frames in the window, and its length
    uint32_t sincePull = UINT32_MAX; // frames since the last pull
    uint64_t pulls = 0, lates = 0;

    void NoteGpu(uint64_t ns);
    // One scheduled frame reached the display: was it over half a refresh late?
    void NoteShown(bool late, const Policy& p);
    // Submit to "safe to show": GPU time, a fixed allowance and the learnt margin.
    uint64_t LeadNs(const Policy& p) const;
    // slackNs = (when the frame would be shown) - now - LeadNs. True: every frame of a
    // whole window had more than a refresh to spare, so show this one a refresh sooner.
    // One shortened hold then removes a refresh of delay from every later frame.
    bool Pull(int64_t slackNs, const Policy& p);
    // The schedule had to move later. Soon after a pull it means the pull was wrong, so
    // the next one must wait for a longer window.
    void NotePush();
    void ResetWindow() { minSlackNs = INT64_MAX; seen = 0; }
};

// Was a frame shown late against its absolute target?
bool LateOnDisplay(uint64_t shownNs, uint64_t targetNs, const Policy& p);

struct Scheduler
{
    uint64_t lastTargetNs = 0;  // the last target handed out (0: none yet / rebuilt)
    uint64_t idealNs = 0;       // the exact ideal time of that frame
    uint64_t rebases = 0, scheduled = 0;

    void Reset()
    {
        lastTargetNs = 0;
        idealNs = 0;
    }
    // The target for the frame being presented now, or 0 (OFF, or no anchor yet).
    // anchorNs: a measured display time on the refresh grid (any past present).
    // lead: the low-latency limits (null: the frame-share limits, the control).
    uint64_t Next(const Policy& p, uint64_t anchorNs, uint64_t nowNs,
                  LeadControl* lead = nullptr);
};

// THE RELATIVE FORM, for an engine that takes a target as "this long after the previous
// frame reached the display" (VK_EXT_present_timing's PRESENT_AT_RELATIVE_TIME, offered
// where absolute targets are not: NVIDIA's Windows driver on an Optimus laptop panel).
// No clock is involved, so there is nothing to calibrate, and a late frame needs no
// rebase: the next one is placed after it. The cadence is a whole number of refreshes
// per frame: WHOLE always k; FRACTIONAL a Bresenham sequence of floor/ceil(ratio) whose
// running sum stays within one refresh of n * ratio (60 fps on 75 Hz: 1,1,1,2 repeating).
// The renderer asks for (holds - 1/2) refreshes after the previous scanout, so the
// frame lands on the refresh `holds` later however the timestamps jitter.
struct HoldCadence
{
    uint64_t accNs = 0;   // the fraction of a refresh carried to the next frame

    void Reset() { accNs = 0; }
    // Refreshes the frame being presented now should stay on screen (0 when OFF).
    uint32_t Next(const Policy& p);
};


// THE CLOCKS a presentation engine may report on. A target time is only meaningful on
// the engine's own clock, so the renderer names one (from the swapchain's time domains,
// or the platform's convention for VK_GOOGLE_display_timing) and verifies it against
// the first reported display times before scheduling anything (Pace_Collect).
// Raw values: QPC is in QueryPerformanceCounter ticks, the others in nanoseconds.
enum class Clock
{
    Unknown,
    Qpc,           // Windows QueryPerformanceCounter
    Monotonic,     // POSIX CLOCK_MONOTONIC
    MonotonicRaw,  // CLOCK_MONOTONIC_RAW
    UptimeRaw,     // macOS CLOCK_UPTIME_RAW (MoltenVK's presentedTime)
};
const char* ClockName(Clock c);
bool ClockAvailable(Clock c);           // readable on this platform
uint64_t ClockNowNs(Clock c);           // 0 when not available
uint64_t ClockToNs(Clock c, uint64_t raw);
uint64_t NsToClock(Clock c, uint64_t ns);
} // namespace PresentPacing
