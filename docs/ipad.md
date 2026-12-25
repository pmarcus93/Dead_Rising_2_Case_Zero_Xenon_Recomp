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
the rest. Not tried yet. The GPU's power is not in these figures and is not measured; Xcode's
Power Profiler gave no data over Wi-Fi (a running app is missing from the process list, and
the template refuses "all processes").

Refuted on the way: the Draw Thread's instructions (33 M a frame, as many as the Main Thread's, at
a low CPI) are not its 50 us fence spin. `CZ_FENCE_PARK_SPIN_US=0` left them at 33 M. Worth knowing
for any spin on Apple silicon (measured on an M4 Pro): `yield` does not slow a loop at all, `isb`
takes 8 ns, and `wfe` rests the core for about 1.35 us or until the watched line is written.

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
The reports are on the iPad: `devicectl device copy from --domain-type systemCrashLogs`.

**Open: a regular spike.** About every 0.85 s the Main Thread spends 5 to 15 ms in `sub_825A3FC0`,
which clips triangles against six planes (it looks like decal placement). In a windowed run the
slow frames came with a period of about a second. The link is likely, not proven.

## Not done

- **Vertex shaders the cache lacks cannot be translated**: DXC is not built for iPadOS, so
  such geometry would be missing. Watch the log for `no translated shader`.
- Sound by ear, saving, leaving and returning to the app: not tested.
- There are no touch controls. A controller or a keyboard is needed.
- The prompts show keyboard keys until a controller is used.
