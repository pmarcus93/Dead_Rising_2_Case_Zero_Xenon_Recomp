# Present pacing on every platform, and fractional refresh ratios

Status (2026-12-21): built on Windows, measured on one Windows laptop's 144 Hz panel at
the title screen (§5: pattern breaks 28-31% -> 2.7%). macOS, Linux and a 75 Hz display are owed (§6). Code:
`runtime/gpu/present_pacing.{h,cpp}` (the arithmetic), the `Pace_*` functions in
`runtime/gpu/vk_renderer.cpp` (the Vulkan side), `tools/present_pacing_test.cpp` (the
scheduler's check). Controls and stats: `docs/instruments.md`, "Present pacing".

## 1. The problem, for any port

A console title paces itself on vblank interrupts. A PC port that caps the frame rate
replaces those with a CPU timer (here `gpu/vd.cpp`), and that timer knows nothing about
the display. Under FIFO each frame is then shown on the first refresh after its GPU work
ends, and frames that end near a refresh boundary fall either side of it at random:

- **Whole ratios** (60 fps on 120 Hz, 2 refreshes a frame): most frames are held 2
  refreshes, some 1 and some 3. On the M4 Pro's crowd route 59-91% were held exactly 2
  before pacing (`macos-build-setup.md`, 2026-12-16).
- **Fractional ratios** (60 fps on 75 Hz is 1.25 refreshes a frame; 60 on 144 Hz is 2.4):
  no cadence holds every frame equally long. The best possible is a fixed rotation:
  1,1,1,2 repeating for 75/60, and 2,2,3,2,3 (in some rotation) for 144/60. Unscheduled
  FIFO gets the same average but rotates its pattern at random, and a frame that falls
  the wrong side of a refresh is held 1 or 4 on a 144 Hz panel. Measured unpaced at the
  title (§5): a quarter of the frames broke the 5-frame pattern.

The fix is to name the refresh each frame is for. Vulkan has three ways to do it, and
this port now uses two (§2).

## 2. Backends

Chosen at device creation, the first that works; each one that stands down says why in a
`[pace]` line, and the line naming what engaged is `[pace] present pacing ... via ...`.

| backend | what it offers | where it was seen |
|---|---|---|
| `VK_EXT_present_timing` (ratified 2025) | absolute and/or relative target times, per-stage feedback, a refresh period from the swapchain, time domains named by the swapchain | NVIDIA 621.47 on Windows (RTX 4050 Laptop): on the Optimus laptop panel, relative targets only, one time domain (present-stage-local) |
| `VK_GOOGLE_display_timing` | absolute `desiredPresentTime`, past actual times, refresh period | MoltenVK (the macOS path since 2026-12-16); some Mesa WSI paths on Linux |
| neither | nothing to schedule with | Intel UHD 101.7088 on Windows (same laptop): `[pace] present pacing and display-timing stats UNAVAILABLE` |

`VK_EXT_present_timing` needs `VK_KHR_present_id2` and `VK_KHR_calibrated_timestamps`
enabled on the device, `VK_KHR_get_surface_capabilities2` on the instance (to ask the
SURFACE, through `VkPresentTimingSurfaceCapabilitiesEXT`, whether it supports timing and
which form), the swapchain created with `VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT`, and a
feedback queue size (`vkSetSwapchainPresentTimingQueueSizeEXT`, 32 here; a present that
would overflow it is sent without a feedback request rather than failing with
`VK_ERROR_PRESENT_TIMING_QUEUE_FULL_EXT`). The device advertising absolute targets says
nothing about a given surface: on the laptop above the device feature reads
`absolute=1 relative=1` and the panel's surface `absolute=0 relative=1`. Ask the surface.

### Absolute targets and the timebase

An absolute target is a time on the presentation engine's clock, so the clock has to be
known. `VK_EXT_present_timing` names it (the swapchain's time domains: QPC on Windows,
`CLOCK_MONOTONIC[_RAW]` on Linux, or swapchain/stage-local domains). This port uses an
absolute target only on a domain the host can read (`PresentPacing::Clock`). The
swapchain-local and stage-local domains would need calibrating with
`vkGetCalibratedTimestampsKHR`, which is not done. `VK_GOOGLE_display_timing` does not
name its clock at all: the platform convention is assumed (MoltenVK
`CLOCK_UPTIME_RAW`, Mesa `CLOCK_MONOTONIC`, QPC on Windows).

**Either way the first 16 reported display times are checked against that host clock**
(each must lie in the last second, not in the future). More than 2 misfits and scheduling
is OFF for the run, loudly, with stats only. Until the check passes nothing is scheduled.

### Relative targets

`VK_PRESENT_TIMING_INFO_PRESENT_AT_RELATIVE_TIME_BIT_EXT` makes the target a DURATION
after the previous present reached the chosen stage (first pixel out here). The renderer
asks for `(holds - 1/2)` refreshes, so the frame lands on the refresh `holds` later
however the timestamps jitter, or later if it is not ready. No clock is involved, so
nothing is calibrated, and a late frame needs no rebase: the next is placed after it.

Its one risk: durations average to the cap only as exactly as the refresh period is known.
A display that falls behind would let presents queue to the swapchain's depth (latency,
then a blocking acquire on cz-draw). So when `VK_KHR_present_wait` shows more than two
presents not yet on the display, that present goes as soon as possible (one short hold)
and the cadence continues. The stats count these as catch-ups. With no present_wait the
guard is absent, and none of the drivers seen lacks it.

## 3. The policy (`present_pacing.h`)

P is the cap's frame period (`Vd_VblankPeriodUs() * 2`), R the refresh period.

| ratio P/R | mode | what each frame gets |
|---|---|---|
| < 1.02 | OFF | uncapped, or the cap at/above the refresh rate: FIFO already shows every frame on the next refresh |
| within 3% of a whole k >= 2 | WHOLE | held exactly k refreshes (absolute: a chain kR apart, the macOS rule unchanged) |
| anything else | FRACTIONAL | absolute: the first refresh at or after the frame's exact ideal time `anchor + n*P` (no rounding carried forward). Relative: a Bresenham sequence of floor/ceil(ratio) whose running sum stays within one refresh of `n * ratio` |

Also OFF whatever the ratio: VSync off (MAILBOX/IMMEDIATE; the extension forbids targets
there), `CZ_VK_PRESENT_PACING=0`, an unknown refresh period (`refreshDuration` 0, which
the extension uses for variable refresh), an unverified timebase (absolute only), and
`CZ_VK_PACE_FRACTIONAL=0` for a fractional ratio (the control for the new mode: the old
macOS rule exactly).

Predicted cadences (`tools/present_pacing_test.cpp` asserts each against a simulated FIFO
display with ±2 ms jitter):

| cap on refresh | ratio | pattern | per period |
|---|---|---|---|
| 60 on 120 Hz | 2 | 2 | every frame 2 refreshes |
| 59.94 on 119.88 Hz | 2 | 2 | the same, no drift |
| 60 on 75 Hz | 1.25 | 1,1,1,2 | 4 frames in 5 refreshes |
| 60 on 74.97 Hz | 1.2495 | 1,1,1,2 with a 1 replacing a 2 about every 33 s | the running sum never strays a refresh from n * ratio |
| 60 on 144 Hz | 2.4 | 2,2,3,2,3 rotation | 5 frames in 12 refreshes |
| 62.5 on 120 Hz | 1.92 | 2 with a 1 every ~12-13 frames | `CZ_FPS_CAP=60`'s 16 ms (below) |

In the simulation the scheduled runs break their pattern 0 times in 4,000 frames; FIFO
under the same jitter breaks it 902 (75 Hz) and 1,473 (144 Hz) times.

**`CZ_FPS_CAP=60` is not 60 fps.** The env path keeps the old whole-millisecond vblank
arithmetic (`vd.cpp`): 60 -> an 8 ms vblank -> 16 ms frames -> 62.5 fps, 4.2% off two
120 Hz refreshes. The old macOS rule stood down on it; it is now a fractional cadence. The
settings-file and menu cap is exact (8,333 us). **Measure pacing with the settings cap**
(`title_bench.py --settings FILE` with `fps_cap=60`), never `CZ_FPS_CAP`.

The refresh period is re-read every ~120 presents and after every swapchain rebuild
(another monitor), and when `VK_EXT_present_timing`'s timing-properties counter moves. A
change counts only above 0.1%: NVIDIA's period is MEASURED (6.9433-6.9438 ms on a
144 Hz panel), and the first build reset the cadence on every wobble.

## 4. How to tell it engaged

```
[pace] VK_EXT_present_timing: features presentTiming=1 absolute=1 relative=1; this surface: supported=1 absolute=0 relative=1, stage queries 0x5
[pace] present pacing ON when a frame cap is below the refresh rate via VK_EXT_present_timing (...)
[pace] present timing RELATIVE on the present-stage-local domain (time domains: PRESENT_STAGE_LOCAL): ...
[pace] display refresh 6.9435 ms (144.020 Hz)
[pace] cap 60.00 fps on 144.020 Hz: FRACTIONAL cadence, 2.4002 refreshes a frame, holds 2 and 3 in a fixed rotation (relative targets)
```

`CZ_VK_PACE_STATS=1` adds a histogram every 1,200 presents (gaps between consecutive
display times in refreshes, with scheduled / rebased / late / catch-up counts), and, on a
domain the host cannot read, four `feedback gap ... refreshes (units check)` lines: the
stage-local domain's units are assumed to be nanoseconds, and gaps that land on whole
refreshes show the assumption holds (they did: 4.00, 2.00, 5.00 on the laptop).

## 5. Measured

Windows 11, i5-13420H + RTX 4050 Laptop (NVIDIA 621.47), on AC power, the game
borderless-fullscreen on the 144 Hz laptop panel (Optimus), 1080p internal, MSAA off,
VSync on (FIFO), a 60 fps cap from a scratch settings file (`fps_cap=60`, exact 8,333 us),
title screen (`tools/title_bench.py`, ~2,470 draws a frame), 2026-12-21. Same binary,
`CZ_VK_PRESENT_PACING=0` against the default, alternated, plus the pre-change binary
(e36b02c) as the null check. Pacing engaged in the RELATIVE form with the fractional
2.4-refresh cadence (§4).

| arm | frames scored | holds outside {2,3} | pattern breaks (period 5) | p99.9 ms | fps |
|---|---|---|---|---|---|
| pacing off, run 1 | 250 | 0.8% | 31.0% | 28.7 | 59.9 |
| pacing off, run 2 | 1,943 | 1.1% | 28.4% | 35.7 | 59.4 |
| pacing off, run 3 | 1,115 | 0.8% | 27.8% | 41.9 | 59.8 |
| old binary e36b02c | 2,074 | 1.3% | 29.3% | 63.5 | 59.0 |
| **paced, run 1** | 3,581 | 0.5% | **2.7%** | 30.0 | 59.7 |
| **paced, run 2** | 2,041 | 0.3% | **2.8%** | 27.5 | 59.7 |

The prediction was "pattern breaks fall from about a quarter of frames to near zero, holds
of 1 and 4+ mostly disappear, frame rate and median unchanged". Pattern breaks fell 10x
(27.8-31.0% to 2.7-2.8%, with no overlap between the arms). Frames held 1 or 4+ refreshes
halved but did not disappear. Frame rate and median (14.7-14.8 ms in every run) are
unchanged. `pacing off` and the old binary agree, so the arm is a valid control. The green
share is ~59% in every arm, as it must be at 2.4 refreshes a frame (60% is the ceiling):
it cannot see this change, which is why the bench gained its CADENCE line. A first paced
probe built before the 0.1% refresh tolerance (§3) scored 9.0% breaks, because the cadence
was reset every couple of seconds.

**Caveats.** Most windows are SHORTER than the 60 s asked for. The fullscreen window was
minimised partway through (`currentExtent 0x0` in run.log; the bench now flags these as
INVALID), so each row scores the frames presented before that. Only paced run 1 is a full
window, and the third paced run was not kept. The two arms do not overlap and every run
has 250-3,581 frames, so the direction is not in doubt. The size of the change (the exact
2.7%) is still a two-run number. The residual is not the catch-up guard (0 or 1 per 1,200
presents in the CZ_VK_PACE_STATS lines). It is frames held 4+ refreshes (0.3-2.3% per
window), so frames that were late, not frames sent early. Their source (the GPU, or the
title's ~3,050-draw frames every couple of seconds) is not measured.

## 6. Owed

- **macOS (MoltenVK, `VK_GOOGLE_display_timing`)**: the code path moved out of
  `#if defined(__APPLE__)` and gained the timebase check, the in-order guard and the
  fractional mode, so it must be re-measured: 60 fps cap (settings file) on the 120 Hz
  panel, `CZ_VK_PACE_STATS=1` against `CZ_VK_PRESENT_PACING=0`, expecting 98.8-99.8% held
  exactly 2 as on 2026-12-16; the swapchain-drag refresh re-read; and a 60 fps cap into a
  75 Hz or 144 Hz external, now fractional instead of standing down. Not compiled on macOS
  in this change (built and run there since, for v1.2.0, but not measured): the Apple-only `clock_gettime_nsec_np` use moved into
  `present_pacing.cpp` behind `__APPLE__`. If MoltenVK ever advertises
  `VK_EXT_present_timing`, that backend now wins over `VK_GOOGLE_display_timing` there.
- **A 75 Hz display on Windows**: the laptop's 75 Hz ultrawide is driven by the NVIDIA GPU
  directly (not through Optimus), so its surface may offer ABSOLUTE targets and a QPC
  domain, which would exercise the absolute path and its timebase check. The game window
  opens on display 0, so the run needs the ultrawide as the main display.
- **Linux**: compiles in principle (POSIX clocks behind `#if`), not built or run. Mesa's
  `VK_GOOGLE_display_timing` (X11/Wayland, RADV/ANV) and any driver's
  `VK_EXT_present_timing` would each take their own path.
- **Absolute targets on a stage-local or swapchain-local domain** (calibration via
  `vkGetCalibratedTimestampsKHR`): stands down today, and says so.
- **The macOS title-screen loss** (`macos-build-setup.md`, 2026-12-16, some windows at
  73.7%) is not investigated here.

## 7. Refresh-aware frame caps (2026-12-21, branch `feat/refresh-aware-caps`)

Pacing makes a fractional cadence regular, but it stays uneven (60 fps on 144 Hz still
holds 2 and 3). The cap menus therefore offer only caps the screen's refresh divides,
refresh/n down to a 20 fps floor, plus OFF (`host/refresh_caps.h`):

| refresh | rungs |
|---|---|
| 144 Hz | 20.57, 24, 28.8, 36, 48, 72, 144 |
| 75 Hz | 25, 37.5, 75 |
| 60 Hz | 20, 30, 60 |
| 59.94 Hz | 29.97, 59.94 (19.98 is under the floor) |

- **The exact refresh period** comes from the presentation engine (present pacing's
  `refreshDuration`, which follows the swapchain's display), else the OS (Windows
  `QueryDisplayConfig`, a rational such as 59940/1000; `host/display_refresh.cpp`), else
  SDL's whole Hz, which is logged as approximate. It is re-read with the window's
  once-a-second display check, and a change above 0.1% (another monitor, a mode change)
  re-snaps the cap: `[refresh] display refresh ... — changed`, then `[vd] frame cap
  re-snapped`.
- **The saved value is the whole number shown rounded** (28.8 is saved as `fps_cap=29`).
  At runtime it snaps to the current screen's nearest divisor; ties go to the lower cap,
  so 60 on 144 Hz becomes 48. The snap is logged (`[vd] frame cap 29 fps does not divide
  144.002 Hz: SNAPPED to 28.8 fps (refresh/5) ...; the saved value stays 29`), and the
  file is not rewritten, so moving back to the old screen restores the old cap. The
  settings file now accepts any 0 or 20..500.
- **The settings/menu path only**, in microseconds (`gpu/vd.cpp` `SettingsCapUs`: the
  vblank is half of n refreshes, rounded to the microsecond). `CZ_FPS_CAP` and
  `CZ_VBLANK_MS` are untouched: they keep the whole-millisecond measurement arm and are
  never re-snapped. Fractional pacing (§3) remains the fallback for a refresh change
  mid-run before the re-snap, for VRR screens, and for env caps.
- Checked by `tools/refresh_caps_test.cpp` (CMake target `refresh_caps_test`): the rung
  lists above, the snaps, the round trip of every rung's saved value, and menu stepping.
- The pacing log's P line now carries the cap with two decimals (`28.80`), so
  `title_bench.py` scores a 144/28.8 cadence as exactly 5 refreshes a frame.

**Measured** on the same laptop: 144 Hz panel, title screen, settings-file cap, one 30 s
run per rung, AC power, 1080p, VSync on.

| cap | `[pace]` | green | pattern breaks |
|---|---|---|---|
| 144 (refresh/1) | stands down: cap at the refresh rate | 56.6% | — (the scene runs ~90 fps here) |
| 72 | WHOLE, 2 refreshes | 99.03% | 1.81% |
| 48 | WHOLE, 3 | 99.93% | 0.14% |
| 36 | WHOLE, 4 | 99.20% | 1.40% |
| 28.8 | WHOLE, 5 | 94.85% / 95.71% (two runs) | 3.48% (second run) |
| 24 | WHOLE, 6 | 99.86% | 0.28% |
| 20.57 | WHOLE, 7 | 100.00% / 99.84% | 0 / 0.32% |

The prediction was about 100% green, no pattern breaks and WHOLE in `[pace]` on every
divisor below the refresh rate. WHOLE held on every rung. Five of the six rungs below the
refresh rate scored 99-100% green.

**28.8 fps is the exception, in both runs.** The misses are frames held 6 refreshes plus
4-12 catch-ups per 1,200 presents. The rungs on either side (24 and 36) are clean, so the
cause is something specific to the 17,361 us vblank. It is not explained. The top rung
equals the refresh rate, where pacing correctly stands down; its 56.6% only says this
machine cannot hold 144 fps in this scene at 1080p.

Owed: a 75 Hz and a 59.94/119.88 Hz screen (only the arithmetic is checked for those);
macOS and Linux exact-refresh sources in practice (the presentation engine's period should
cover macOS); the 28.8 fps residual.

## 8. A late frame under a cap (`CZ_CAP_LATE`, 2026-12-22)

**The problem.** The cap is two guest vblanks, and the title releases a frame only on a
vblank. So a cap is also a ladder: at 75 fps the steps are 6.67 ms, and a frame that needs
14 ms is held to 20.

**What did not work: a short vblank with the display doing the pacing.** At a cap equal to
the refresh rate under FIFO the cap looks redundant, so the first version used OFF's 1 ms
vblank there. The crowd got faster and the light scenes got uneven: over half their frames
came under 10 ms apart and about a third over 20 (about 10, 10, 10, 30), at an unchanged
75 fps average. FIFO evens out what is shown, not when the game runs its frames. Cap OFF
with vsync on has the same unevenness, and still does. An average, or a crowd-only
reading, does not show it.

**What ships.** The vblank period stays. The title's swap scheduler (`sub_82841878`) wants
each frame at `last due + 2`; when that tick has already passed, it queues the frame for the
very next one. The queue is readable (`dev+0x418C`, head and tail at `+0x420C`/`+0x4210`),
so a queued frame that waits for ONE more tick, at least a whole cap period after the last
release, has that vblank delivered at once (`gpu/vd.cpp`, `CapLateArm`). Frames that are on
time are untouched, and no release comes sooner than the cap allows.

**Measured** (i5-13420H, RTX 4050 Laptop, 2560x1080, 74.99 Hz, vsync on, cap 75):

| run | crowd mean | crowd p99 | light scenes under 10 ms | over 20.5 ms |
|---|---|---|---|---|
| `=0`, the control (one run) | 16.16 ms | 21.8 | 0.0% | 0.2% |
| `=1` (one run) | 14.05 ms | 17.5 | 0.0% | 0.1% |
| cap OFF (one run) | 13.90 ms | 31.3 | 54.2% | 29.0% |

Separate runs drift with the laptop's clock, so the size of the gain is read from arms
alternating every 120 frames in one run: mean -0.61 +/- 0.17 ms (lower in 28 of 33 pairs),
p99 21.0 -> 17.3 ms (32 of 33). The prediction was -1.5 ms or more: the control arm was
already near 75 fps in that run, so there was little left to gain in the mean. A 37.5 fps
cap stayed even through light scenes and a minimise and restore (no crowd run).

On by default on iPadOS too since 2026-12-24: at a 60 fps cap on its 60 Hz screen a late frame
was held to 25 ms, which that screen cannot show evenly. Its effect there is not measured yet.

Owed: the iPad measurement; macOS and Linux, where the default is off; a crowd at 37.5 and 25; cap OFF under vsync.

## 9. The delay pacing added (2026-12-25)

**The complaint.** Input lag at a 30 fps cap, more than at higher caps, reported by a player
on several platforms.

**The cause this section is about.** Naming a refresh means holding a finished frame until
it. Both forms held it for a share of the FRAME, so the wait grew as the cap dropped:

- *Absolute*: the chain was left alone while a target lay between half a frame and two frames
  after the submit. At 30 fps that is 17 to 67 ms, for a frame the GPU ends in about 8.
- *Relative*: each frame is held k refreshes and frames arrive once per k refreshes, so a
  frame left waiting by one hitch was never worked off. The guard allowed one frame waiting
  ahead of the one being presented: a whole frame, 33 ms at 30 fps.

Three frames in flight is not it: Apple only, and at a cap the GPU is done long before the
slot is needed. Nor is the 2,048-draw recording chunk, which queues nothing.

**The fix** (`LeadControl`, both forms). The lead is what the frame needs: its recent peak
GPU time, 6.5 ms for what the timestamps miss, and a margin that grows a quarter refresh when
separate frames are late within 300 of each other, and shrinks slowly. When every frame of a 30-frame window had more than 1.25
refreshes to spare, one frame is held one refresh less, which takes a refresh of delay off
every later frame. If the schedule must then move back, the next window is twice as long.
The relative form has no clock to compare with, so it predicts its display time from the last
`present_wait` completion plus the holds requested since.

**Simulated** (`tools/present_pacing_test.cpp`, `DelayCases`: 30 fps, 8 ms GPU plus the 4.6 ms
measured below, a hitch every 1,500 frames, the cap's timer up to 300 ppm off the display's). Mean
delay over unscheduled FIFO:

| | control | low latency | uneven holds, control / low latency / FIFO |
|---|---|---|---|
| absolute, 60 Hz | 7-19 ms | 4-8 ms | 0.3% / 0.3% / 7% |
| absolute, 120 Hz | 10-19 ms | 4-6 ms | 0.2% / 0.3% / 14% |
| relative, 60 Hz | 14-26 ms | 4-9 ms | 0.2% / 0.3% / 7% |
| relative, 120 Hz | 12-17 ms | 3-8 ms | 0.2% / 0.3% / 14% |

**Measured** (M4 Pro, macOS, title screen, 720p internal, MetalFX, 120 Hz, VSync on, one 60 s run
an arm, other work on the machine, `CZ_VK_PACE_TRACE`, first 300 presents dropped). Delay is from
`vkQueuePresentKHR` to the display time `VK_GOOGLE_display_timing` reports.

| fullscreen | median delay | held evenly |
|---|---|---|
| 30 fps, pacing off | 19.6 ms | 99.4% |
| 30 fps, control (`CZ_VK_PACE_LOW_LATENCY=0`) | 44.4 ms | 99.1% |
| 30 fps, low latency, 3 ms allowance | 21.4 ms | 97.1% |
| 60 fps, low latency, 3 ms allowance | 24.2 ms | 99.1% |

At 30 fps, 38 of the low-latency arm's 40 uneven frames fell in its first 200 scored presents,
with targets about 1 ms before the frame was done: hence 6.5 ms. At 1920x1200 in play (GPU
8-18 ms) the 6.5 ms build waited 19-35 ms.

**The first build went unsteady after VSync was switched off and on** (found in play,
2026-12-25; 1920x1200, 30 fps cap). Submits stayed even (33.2-33.5 ms) and held frames fell from
about 99% even to 55-66%, at 3.5, 4 and 5 refreshes. Every frame was shown a constant 4.2 ms, half
a refresh, after its target: the ProMotion panel can show frames on half refreshes. The WHOLE
chain was snapped to the latest display time each frame, so it followed its own output from one
half step to the other, and half a refresh also counted as late, which raised the margin. Now the
chain only leans 1/64 of a small error a frame, late means 3/4 of a refresh, and a new swapchain
forgets the old one's display times. `HalfStepCases` reproduces it: 1,808 of 2,699 frames uneven
before, 0 after. Confirmed in play: mostly 91-100% even after the same switch.

What was left were pairs of a frame 4 or 8 ms late and the next catching up, from frames that were
ready in time: the target was exactly ON a refresh, and one that came microseconds early was
missed (`EdgeCases`: 1,249 of 2,699 uneven, 0 when aimed R/8 earlier). In play, uneven frames
among those the game submitted on time, per build, one session each and not the same scenes:
14.6%, then 2.4%, then 1.9% (rows without a real display time dropped). The gaps over 50 ms that remain
were first blamed on the title submitting late. That was wrong: joined with `CZ_VK_FRAME_TRACE`
(one session, 172 s), all 18 long gaps in menus and loading were swaps with nothing drawn since the
last one, which the renderer does not present ("swap: nothing recorded"); the title still swapped
every 33 ms. Why it draws nothing there, and whether the console does the same, is not
established. In the 3D scenes one long gap was a late submit and 11 were frames ready in time but
shown one or two refreshes late, cause unknown. The small steps left in the crowd are half a
refresh late, from frames ready less than about 3 ms before their target. Accepted: `LateOnDisplay`
does not count them, and a longer lead would cost up to a refresh of delay.

**RETRACTED: "the swapchain fills and frames are shown 100 ms late".** An earlier version of this
section said so, from delays of exactly images x frame time (100 ms with three images at 30 fps, 67
with two; always seen in a window, and for 22% of one fullscreen session). It is not a display
time. When Metal reports no `presentedTime`, MoltenVK puts the time its callback ran in
`actualPresentTime` (`MVKImage.mm`, `endPresentation`: `if (actualPresentTime == 0) ... = now`), and
the callback ran when the drawable was reused: those "display times" sit 0.03-0.08 ms before our
own present call three frames later and copy its jitter. A fix built on them (leave one frame out to
empty the queue) skipped 5 frames in 50 s and changed nothing, which is what exposed it. In that
state the real delay and evenness are UNKNOWN. Drop such rows of a trace before reading it.

**On macOS `VK_KHR_present_wait` is not a display time.** It completed 10-13 ms after the present
call in every arm, including those with a reported delay of 40 ms: it tracks the GPU finishing. So the F6
graph and the `present to display` stat are wrong there, and so is any figure read from them.

Owed: the delay in a window, by some other instrument, the iPad, and real displays on Windows
(the relative form) and Linux. The scheduler test passes on macOS and on Linux (Ubuntu 22.04, x86_64).
