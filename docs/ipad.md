# The iPad build (experimental)

The game runs on an iPad Air M1 (8 GB, iPadOS 27.3.1), sideloaded with a free Apple ID. It
was first played on 2026-12-24, with a Pro Controller: see "How it performs".

## Build and install

You need Xcode signed in to an Apple ID, the iPad connected with Developer Mode on, a
generated `ppc/`, and an unpacked `assets/` with its shader cache from the Mac version.

```
tools/build_deps_ios.sh                                      # once: SDL2, ffmpeg, MoltenVK
CZ_TEAM=<team id> tools/build_ios.sh --install <device id>   # `xcrun devicectl list devices`
```

The app icon is cut from the box art in your unpacked game when the app is built, and is the
project's own icon when there is none. No game art is in the repository.

Copy the game's data once; reinstalling the app keeps it. The overlay folders
(`game_patched`, `game_kbm`, `game_bootskip`) are optional, the app generates missing ones.

```
for d in game shader_spv; do
  xcrun devicectl device copy to --device <device id> --domain-type appDataContainer \
    --domain-identifier io.github.pmarcus93.casezeropad \
    --source assets/$d --destination Documents/assets/$d
done
```

The app carries the button icons (`kbm_chips`, `pad_chips`). It needs both to show a PlayStation
or Nintendo pad's own buttons: `game_kbm` holds the table the icons are swapped by, and is only
generated when `kbm_chips` is there. Checked on the iPad on 2026-12-24: How to Play and the settings
panel in all three layouts, with synthetic input and no controller connected.

`tools/run_ios.sh <device id> <out dir> [seconds] [KEY=VALUE ...]` runs it with the log on the
Mac and takes a screenshot. The app also writes `cz_runtime.log` in its Documents folder. An
app signed with a free Apple ID stops opening after 7 days; install it again to renew it.

## Measuring it

`python3 tools/crowd_bench.py run --ipad <device id>` walks the recorded route into the busiest
crowd on the iPad and scores it, as it does on a computer: frame times, the share of frames that
missed 60 fps, CPU time per thread and the heat at both ends. It takes a bit over a minute, runs
fullscreen with the cap off, and uses a copy of the iPad's own settings. The iPad must be unlocked.
Compare runs only when they started at the same heat.

With `--env CZ_THREAD_COUNTERS=120` the run also logs each thread's instructions, clock and core
type, and `python3 tools/thread_counters_report.py --timeline <run dir>` compares the first seconds in
the crowd with the last. Use `--soak 180 --load-wait 35`: the slowdown can start a minute after
launch, and the frame rate can still change 70 s into the crowd.

The performance panel (settings, Game tab) shows the same things on the screen. For which
function takes the time, Instruments' Time Profiler attaches to the running app by its process id:

```
xcrun devicectl device info processes --device <device id> | grep CaseZero
xcrun xctrace record --template 'Time Profiler' --device <udid> --attach <pid> \
    --time-limit 8s --output cpu.trace
```

## What iPadOS does differently

Measured with a small probe app before any of the runtime was touched.

- **Address space, not memory, is the first limit.** The guest needs 4 GB in one piece. A
  plain app got it, but had only 3.8 GB left beside it, and Metal buffers ran out there with
  1.3 GB of its memory allowance unused. The `increased-memory-limit` entitlement raises that to
  63 GB. A free Apple ID may use it; `extended-virtual-addressing` it may not, and it is
  not needed.
- **Memory.** A plain app is killed at 5,120 MB. With the entitlement iPadOS reports 8 GB,
  but on this 8 GB iPad allocation stopped at 5.8 to 6.0 GB. The title screen uses 2.5 GB. The
  runtime logs its footprint every 10 s (`[mem] footprint`), because the kill is silent.
- **`shm_open` is refused**, so the three physical views are made with `vm_remap`
  (`kernel/memory.cpp`). A page read through all three counts three times.
- **There is no Vulkan loader.** MoltenVK is linked in, and refuses an instance that asks for
  `VK_KHR_portability_enumeration`, which is a request to the loader.
- **The SDK stamp.** SDL 2.32 uses UIKit's app-delegate lifecycle, and apps built with the
  iOS 27 SDK must use scenes. `tools/build_ios.sh` marks the binary as built with SDK 26.
- **`~/.cache` cannot be written**; the pipeline cache goes to `Library/Caches`.
- **A controller also types.** UIKit delivers a pad's presses as interface presses too, and
  SDL turned them into keys (A was also Return, which is START; the sticks were also the
  arrows), so every press reached the game twice. `tools/build_deps_ios.sh` patches SDL's
  table out. Trace with a Pro Controller: 66 phantom key presses before; none after, with A, B,
  X and the d-pad all pressed. `CZ_INPUT_TRACE=1` now names keys and mouse buttons.
- **A Nintendo pad's face buttons arrived by letter.** Apple's framework reports the button
  marked A as A, and SDL 2.32's code for it does not read the hint that asks for positions
  (`settings-menu.md`, CONTROLLER LAYOUT). The prompts were right and the presses were not: a Pro
  Controller's A and B, and X and Y, were the wrong way round. `ReadByLetter` in
  `host/window.cpp` swaps them back for a Pro Controller and a pair of Joy-Cons.
- **A DualSense on a cable took the game's sound.** Over USB the pad is also a sound card, and
  iPadOS plays through whatever was connected last (the log named the route:
  `USBAudio 'DualSense Wireless Controller'`). An app cannot choose its output there, only ask for
  the built-in speaker, and only in the play-and-record category. `audio/audio_route_ios.mm` does
  that while a PlayStation pad has the sound and leaves every other output alone.
  `CZ_PAD_SPEAKER=1` is the control arm. The log has a line for each change of route.
- **A touch was a mouse click**, which is attack. Touches count only in the settings panel.
- **There is no launcher**, and settings start at 1280x720, 30 fps, no MSAA and zombie detail
  1.0. The in-game settings panel changes them.

## How it performs

One play session of about ten minutes, 1280x800 with MetalFX, 60 fps cap, before the late-frame
fix: most light scenes held 60 fps, and memory stayed near 3.1 to 3.4 GB. A scene of exactly
5,090 draws ran at 53 fps for about two minutes, then fell to 48 and stayed there, with the CPU
time of a frame up about 20% for the same work. That looks like the iPad slowing down as it
warms, but the log could not say so then. It can now:

- `[heat]`, every 10 s: the system's thermal state, and whether Low Power Mode is on.
- **Game Mode** is on (`GCSupportsGameMode`), confirmed in Apple's Metal HUD. Its effect on frame
  times is not measured.
- **A frame late for the cap is released at once** (`CZ_CAP_LATE`, `present-pacing.md` section 8).
  At a 60 fps cap it used to wait until 25 ms. On by default here; not measured on the iPad.

Apple's HUD reads about 14 ms of GPU time in light and heavy scenes alike, so it does not say how
close the GPU is to its limit: the GPU probably lowers its clock when it has time to spare.

Owed: the crowd route with `CZ_CAP_LATE` at 1, 0 and 1. It needs the route's debug flags
(`tools/part80_crowdroute.sh`), or Chuck dies and the run returns to the title.

### The crowd route, 2026-12-24

`crowd_bench.py run --ipad`, 20 s standing in the crowd (about 4,400 to 5,000 draws), fullscreen,
1280x800 with MetalFX, no cap. The iPad said `serious` at the start and end of every run.

| run | frame, mean ms | missed 60 fps | game logic, CPU ms | cz-draw, CPU ms | GPU ms |
|---|---|---|---|---|---|
| normal, first | 18.89 | 65% | 15.85 | 11.11 | 13.07 |
| normal, last | 19.79 | 80% | 16.80 | 11.91 | 13.81 |
| 1920x1200 | 22.98 | 84% | 15.59 | 11.80 | 16.03 |
| `CZ_VK_NO_DODRAW=1` (no draw work) | 16.66 | 4% | 6.16 | 2.10 | 6.62 |

One run each. **The title's Main Thread needs 6 ms when we do not draw and 16 when we do**, so most of
its time is not its own code. **The next section measured why: the iPad lowers its clock.** A Time Profiler run found the four frame threads on the efficiency cores
for about half of their time.

### Why the crowd is slow: the clock, not the work (2026-12-24)

`CZ_THREAD_COUNTERS=120`, one run in the crowd that started cool (`nominal`), one with
`CZ_VK_NO_DODRAW=1` that started hot (`serious`). Main Thread:

| moment | CPU ms | instructions, M | fast cores | slow cores | time on the slow cores |
|---|---|---|---|---|---|
| in the crowd, first 6 s | 6.3 | 29 | 3.00 GHz | 2.06 GHz | 7% |
| about 15 s later | 9.6 | 32 | 1.78 | 2.06 | 15% |
| end of the run | 15.4 | 35 | 1.34 | 1.63 | 70% |
| no draw work, end of the run | 6.5 | 33 | 2.51 | 2.05 | 4% |

The work is nearly the same in every row. **Cool, the crowd is far inside a 60 fps frame** (6.3 ms
of game logic, 4.5 ms of `cz-draw`); then the fast cores fall from 3.0 to 1.3 GHz and
the scheduler moves the threads to the slow ones. Every thread slows together, which is
why it looked as if drawing slowed the game's logic. So what counts on the iPad is the energy of a
frame, CPU and GPU together. How it divides between them is not measured.

A third run, on battery and after a longer rest, held 3.0 GHz in the crowd for about 48 s, then fell
to about 1.4 GHz within a few seconds, while the system still said `nominal`. The first run was
plugged in and held it for about 7 s. Two things changed at once (the cable and the rest), so this
does not say which one mattered. **A run shorter than a minute from cool can miss the drop entirely.**

**The same frame costs three times the CPU energy at full clock.** One run on battery, about seven
minutes after the previous one, energy as the kernel bills it (CPU only):

| in the crowd | CPU power | CPU energy a frame | fps |
|---|---|---|---|
| full clock (3.0 GHz), about 18 s | 4.1 W | 72 mJ | 57 |
| after the drop | 1.0 W | 25 mJ | 42 |

The game's threads need only a part of the frame at 3.0 GHz (6 ms of 16.7 for the Main Thread), so they
sprint and then wait, which is the most expensive way to do the work. The lever this points to: let
work that is not on the critical path run on the slow cores (2.06 GHz), and need less peak clock on
the rest. The GPU's power is not in these figures and is not measured; Xcode's
Power Profiler gave no data over Wi-Fi (a running app is missing from the process list, and
the template refuses "all processes").

Refuted on the way: the Draw Thread's instructions (33 M a frame, as many as the Main Thread's, at
a low CPI) are not its 50 us fence spin. `CZ_FENCE_PARK_SPIN_US=0` left them at 33 M. Worth knowing
for any spin on Apple silicon (measured on an M4 Pro): `yield` does not slow a loop at all, `isb`
takes 8 ns, and `wfe` rests the core for about 1.35 us or until the watched line is written.

### The clock explanation tested against the frame cap (2026-12-25)

Eight valid runs on battery, each 180 s in the crowd (about 4,400 to 5,000 draws), MetalFX on, zombie
detail 1.0. Main Thread, last 12 s; the two values are the two runs. Rest before a run varied from 4 to
29 minutes.

| arm | fps | CPU ms | instructions, M | CPI | fast cores, GHz | CPU power, W | GPU ms |
|---|---|---|---|---|---|---|---|
| 30 cap, 1280x800 | 30.0 / 30.0 | 6.7 / 6.9 | 32.8 / 33.4 | 0.57 / 0.58 | 3.01 / 3.01 | 2.5 / 2.6 | 20.3 / 19.9 |
| 60 cap, 1280x800 | 53.9 / 54.4 | 14.8 / 14.4 | 33.4 / 32.8 | 0.59 / 0.60 | 0.99 / 1.02 | 1.6 / 1.5 | 12.7 / 12.7 |
| 60 cap, Low Power Mode | 47.0 / 46.6 | 15.7 / 15.7 | 32.9 / 33.1 | 0.69 / 0.67 | 0.91 / 0.89 | 1.1 / 1.1 | 14.6 / 14.8 |
| 30 cap, 1920x1200 | 30.0 / 30.0 | 7.3 / 7.9 | 33.0 / 32.7 | 0.61 / 0.60 | 3.01 / 2.64 | 2.5 / 2.0 | 26.1 / 26.0 |

- **It is the clock.** Predicted before the runs: instructions within 10% between the caps if the clock
  is the cause. They are within 2%. So extra work or spinning at 60 fps is ruled out here. Memory
  contention is small: CPI rose by up to 15% just after the drop and 3 to 4% at the end, while the clock
  fell to a third.
- At a 60 cap the CPU takes 4 W on the walk and up to 5.8 W entering the crowd. Full clock ended 7 s
  before the crowd after 9 minutes of rest, and 10 s into it after 28. Rest delays the drop, and the end
  is the same.
- About 70 s into the crowd both 60 cap runs sped up by themselves (42 to 53 fps, and 48 to 58).
  Cause unknown.
- In Low Power Mode the drop is there from the start, on an iPad that stays `nominal`.
- 1920x1200 at 30 fps held 30.0 in both runs, but in one the clock stepped to 2.6 GHz after two minutes.
  That run had rested 4 minutes and the others longer, so resolution and rest are not separated. How
  much the GPU's power matters at 60 fps is still not measured.
- **The same walk on the slow cores costs a fifth of the CPU energy**: 13 mJ a frame with the Main
  Thread entirely on them (Low Power Mode, 43 fps) against 67 mJ at 3.0 GHz (60 fps). Not a like for like
  comparison: the power mode, the frame rate and every thread's clock differ too.
- **The `cz-guard` threads cost as much CPU as the Main Thread**, and the panel does not show them: 8.0 ms and
  40 M instructions a frame entering the crowd at full clock, 21% of all the counted CPU time, three
  quarters of it on the fast cores. In a Time Profiler recording from 2026-12-24, 87 to 89% of it is
  `GuardFold`, the content hash over vertex and texture data.

**Asking for the fast cores: no gain shown, not kept.** Quality-of-service classes on the frame's
threads (user interactive) and the guard workers (user initiated), alternated on and off:
18.83 / 20.89 / 21.10 ms on, 20.79 / crashed / 21.28 off. The one large difference is the first pair,
the start of the set. Not checked: whether the threads did move to the fast cores.

**Open: a crash, once in 11 fullscreen runs.** In the menu, before the crowd: signal 11 in Apple's
`IOGPUResourceSetPurgeable`, with an address that is not a resource. The report could not say which
call led there; since then it prints the host's call stack on Apple systems.

It came back once on 2026-12-24, again before the crowd route began, now with a
host stack: `MVKCommandEncoder::encode` < `MVKCommandBuffer::submit` <
`MVKQueueFullCommandBufferSubmission::submitCommandBuffers`, on a MoltenVK dispatch worker, reading
a garbage pointer. So the command list being encoded was already damaged. Not proven: a command
buffer reset or freed while the asynchronous submit still walks it. `CZ_MVK_SYNC_SUBMIT=1` (encode
inside the submit) is the first thing to try.

A third crash the same day, at the same moment, on `cz-draw` itself: `MVKCmdPushConstants::setContent`
< `ParRec_RecordInstance` < `EndRendering`, at address 0x2400. Three crashes in three places under
MoltenVK or Metal suggests damaged memory. **It could not be repeated:** 86 further starts past
that moment, no crash. 58 submitted asynchronously (30 of them the exact crowd benchmark up to the
jump) and 28 with `CZ_MVK_SYNC_SUBMIT=1`, so nothing here says whether the asynchronous submit is
involved. MoltenVK 1.4.2 signals a fence only after it has finished reading the command buffers,
and the waits before our resets read correct. An AddressSanitizer build of the runtime (not of the
generated code or MoltenVK) reached the menu and the crowd on a Mac with no bad write.

A fourth, on 2026-12-24 at 13:57, again as the DebugJump screen came up, and the first with Apple's
full report: signal 6, `abort()` inside Apple's GPU driver (`AGX::RenderContext`, starting a render
encoder) < `MVKCmdClearImage::encode`, on MoltenVK's queue thread. The only colour clear a normal
frame records is the one that blackens the bars of the swapchain image (`vkCmdClearColorImage` on
`R->swap.images`), so that is probably the one. At that moment `cz-draw` was recording the next
frame, inside `SnapshotViewSlot` > `RunImmediate` > `vkQueueWaitIdle`. 2.7 GB in use, 5.5 GB free,
heat `nominal`. Checked and not the cause as far as the code shows: MoltenVK's `waitIdle` does wait
for the queue thread; no command pool is used by two threads; Vulkan validation on a Mac through
the same screen reports no lifetime or threading error. **Suspected, not proven:** MoltenVK 1.4.2
releases a swapchain image's old drawable inside `vkAcquireNextImageKHR` without a lock, while its
queue thread may still use it. Our fence order leaves little room for that overlap.
A fifth and a sixth, on 2026-12-25, both 20 to 24 s after launch around the DebugJump step, in 10
starts of the installed `v1.3.0-18-g86fbc5e-dirty`: signal 5 in `libsystem_malloc` under `operator new`, called
by `PacingGraph::Render` on `cz-draw`; and signal 11 in Apple's GPU driver under
`MVKCmdBufferImageCopy::encode`, on MoltenVK's queue thread. The first fits damaged heap memory, since the
panel only asked for memory. No Apple report was found for either.
A seventh the same day, at the same step, in 12 starts of the build with the two helper-thread
fixes below, with the AES hash on: signal 11 on `cz-draw` in `vkCmdPushConstants`, called by
`ParRec_RecordInstance`, at a host address that is no pointer (`0x1a4a651956f5f4ec`). Three crashes in three
different places at one step again suggest damaged heap memory. The cause is not known.
The reports are on the iPad: `devicectl device copy from --domain-type systemCrashLogs`.

**Open: a regular spike.** About every 0.85 s the Main Thread spends 5 to 15 ms in `sub_825A3FC0`,
which clips triangles against six planes (it looks like decal placement). In a windowed run the
slow frames came with a period of about a second. The link is likely, not proven.

### Two fixes for the helper threads, one kept (2026-12-25)

The three `cz-guard` threads take about a fifth of the CPU time. Two changes were built and compared
in one build with a switch each: ask iPadOS to run them on the slow cores (quality-of-service class
UTILITY), and compute the content hash with the AES instructions (`CZ_VK_NO_GUARD_AES=1` is the
control). 60 fps cap, 1280x800, 120 s in the crowd, back to back on a hot iPad after one warm-up run,
in the order cores, hash, both, neither, neither, both, hash, cores. The two runs of each arm:

| arm | fps | late frames | CPU mJ a frame | cz-guard ms | cz-guard M instructions | on slow cores |
|---|---|---|---|---|---|---|
| neither | 54.7 / 53.6 | 33% / 34% | 27.9 / 28.1 | 11.6 / 11.7 | 35.9 / 36.1 | 61% / 60% |
| slow cores | 55.4 / 52.8 | 28% / 43% | 27.0 / 27.7 | 11.5 / 11.6 | 36.7 / 37.3 | 100% / 100% |
| AES hash | 55.2 / 54.8 | 28% / 31% | 26.8 / 26.6 | 8.8 / 9.1 | 19.7 / 20.8 | 61% / 62% |
| both | 55.0 / 55.6 | 32% / 26% | 27.1 / 25.5 | 9.6 / 8.8 | 22.7 / 20.2 | 100% / 100% |

- **The slow cores were dropped.** iPadOS obeys the request completely, but its two runs lie on both
  sides of the control in frame rate and late frames. Once hot, these threads already spend 60% of
  their time there. The prediction was up to 13% less energy a frame; the four runs with it average
  2% less than the four without.
- **The AES hash was kept.** It takes 40 to 45% off the threads' instructions, about 23% off their
  time, and about 4% off the CPU energy of a frame (four runs with it against four without). The
  difference in frame rate, about 1 fps, is no larger than the spread between runs, so it is not
  claimed as a gain in smoothness.
- **Not known:** whether either one holds full clock for longer from a cool start. There is one cool
  pair only, neither against both: 56.9 against 53.1 fps, the clock falling at 9 s against 4 s.
- Neither fix brings a steady 60. On a hot iPad the Main Thread needs 14 to 15 ms at 1.0 GHz with
  either one, and it is what has to fit.

## Not done

- **Vertex shaders the cache lacks cannot be translated**: DXC is not built for iPadOS, so
  such geometry would be missing. Watch the log for `no translated shader`.
- Sound by ear, saving, leaving and returning to the app: not tested.
- There are no touch controls. A controller or a keyboard is needed.
- The prompts show keyboard keys until a controller is used.
