# macOS build box (`ssh czmac`) — milestone C runbook

The macOS counterpart of `windows-build-setup.md`. Set up 2026-10-09 on the operator's
**M1 MacBook Air (8 GB, 16 KB pages, 4P+4E cores, macOS 15.7.3)**. Release plan
milestone C; this records C.0 (the arm64 build) and what C.1-C.3 turned out to be.

**Since 2026-10-19 the fork continues on an M4 Pro** (not over `ssh czmac`; built
locally). "Still owed" and the log at the end are the current state; the sections before
them are the original bring-up and the v1.1.3 release.

## Access

- `~/.ssh/config` on the Linux box: `Host czmac`, key `~/.ssh/id_cz_macbuild`
  (passphrase-less, dedicated, `IdentitiesOnly yes`), verified with `SSH_AUTH_SOCK` unset.
- **Remote Login**: `systemsetup -setremotelogin on` refuses without Full Disk Access.
  `sudo launchctl load -w /System/Library/LaunchDaemons/ssh.plist` works, and
  `systemsetup -getremotelogin` may still print `Off` afterwards. "Connection refused" on
  port 22 means sshd is not loaded.
- A program started over SSH CAN open a window on the logged-in desktop (Cocoa, MoltenVK
  swapchain, both verified), but `screencapture` from SSH returns only the wallpaper:
  sshd has no Screen Recording permission. The picture needs the operator's eye or a
  `CZ_VK_FRAME_DUMP`.

## Toolchain

Apple clang 17 from the Command Line Tools; Homebrew at `/opt/homebrew`:
`cmake ninja pkg-config python@3 sdl2 ffmpeg vulkan-headers vulkan-loader molten-vk
vulkan-tools glslang spirv-tools zstd`. Every ssh command starts with
`eval "$(/opt/homebrew/bin/brew shellenv)"` (`~/.zprofile` carries it for login shells).

## Layout and how source moves

```
~/cz/Dead_Rising_2_Case_Zero_Xenon_Recomp   clone of the public repo
~/cz/{XenonRecomp,XenosRecomp,XenonLive}    rsynced from Linux (patched / private)
```
Commit on Linux, then
`git push -f czmac:cz/Dead_Rising_2_Case_Zero_Xenon_Recomp <branch>:refs/heads/from-linux`
and `git reset --hard from-linux` there. `assets/game` and `assets/shader_spv` were rsynced.

## Build

```
cd ~/cz/XenonRecomp && cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C build
cd ~/cz/Dead_Rising_2_Case_Zero_Xenon_Recomp && mkdir -p ppc && cd config && \
  ~/cz/XenonRecomp/build/XenonRecomp/XenonRecomp CaseZero.toml ~/cz/XenonRecomp/XenonUtils/ppc_context.h
cmake -S runtime -B runtime/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DXENON_ROOT=$HOME/cz/XenonRecomp -DXENOS_ROOT=$HOME/cz/XenosRecomp -DXLIVE_ROOT=$HOME/cz/XenonLive
ninja -C runtime/build -j4        # NOT more: 8 GB, swap reached 3.4 of 4 GB at -j4
```
The 228 recompiled TUs take ~6-7 min at -j4.

## What milestone C needed (branch `macos-port`, merged into master and pushed as `1dfc48d` on 2026-10-10)

| item | what it was |
|---|---|
| C.0 arm64 build | `-msse4.1 -mavx` made x86-only; `-Wl,-force_load` for ld64. **228 TUs, zero errors.** Generated code differs from Linux only in weak wrappers replacing `alias` (Mach-O has none) |
| XenonRecomp | **`lwsync`/`eieio` were compiler-only fences, which is correct only under x86 TSO** — on arm64 they are now `dmb ish` via `PPC_LWSYNC()`/`PPC_EIEIO()` in `ppc_context.h` (x86 codegen unchanged); its arm64 `__rdtsc()` yields to a consumer's macro; FPCR write widened to 64 bits |
| C.1 16 KB pages | null-page trap sized by `sysconf(_SC_PAGESIZE)` (covers guest 0..0x3FFF on Apple Silicon) |
| C.2 memfd | `shm_open` + immediate `shm_unlink`; the aliasing self-test passes |
| C.3 MoltenVK | **does not fire**: every REQUIRED feature present. But the bindless heap was sized from the ORDINARY limit (256 on MoltenVK) instead of the UPDATE_AFTER_BIND one (1,000,000): 256 slots, every-frame texture re-upload, **240 ms title frames -> 15.7 ms** once fixed |
| misc | Vulkan portability enumeration + `VK_KHR_portability_subset`; crash-report pc from the arm64 mcontext; sysctl for CPU/OS/RAM; `hw.physicalcpu`; thread names; no weak undefined `__llvm_profile_write_file` |

## Measured (2026-10-09, headless and windowed)

- `--smoke` OK (58,289 entries); `--diag` verdict: the renderer CAN run.
- Title screen headless: ~3,050 draws, **15.7 ms/frame median**, GPU 7.0 ms.
- Windowed: Cocoa + MoltenVK swapchain 1280x720 FIFO, 1,866 frames in 25 s.
- **The first windowed runs were BLACK** while `CZ_VK_SWAPCHAIN_DUMP` read the correct title
  picture back out of the swapchain: `SDL_Vulkan_CreateSurface` makes its NSView on the
  calling thread, which is the renderer thread. The Metal view is now made on the main
  thread at window creation and the surface built from its layer with
  `vkCreateMetalSurfaceEXT`. **Operator-verified 2026-10-10: the title screen shows.**
  For Case West: any SDL2 + Vulkan port whose renderer thread creates the surface has
  this bug on macOS only.

## Purple reflections — a cross-platform bug MoltenVK made visible (2026-10-10)

Every reflection on the Mac had a magenta wash. The arms split it in two runs:
`CZ_VK_NO_CUBE=1` removed it, then `CZ_VK_NO_CUBE_SNAPSHOT=1` removed it too, with the
416,548 fetches of SHIPPED cube maps still bound — so it was the cube the title RENDERS.
F9 (`CZ_VK_SNAP_DUMP`, now also dumping every cube face) showed each 80x80 cube face
filled only in its top-left 64x64: `CopyFaceIntoCube` clamped to `faceExtent` (guest
texels) while the image is `RS(faceExtent)`. The unwritten band is whatever the
allocation held — magenta on MoltenVK. It exists on EVERY platform at any internal
resolution above 720p; only the colour of the garbage differed. Fixed by clamping to
the image and clearing the cube at creation. **Operator-verified: "reflections are fine
now"; and on Linux at 3440x1440 the same day: "reflection looks fine".** For Case West: same engine, same cube path — check the clamp.

## Release (v1.1.3, 2026-10-14) — the original project's macOS artifact

The current procedure is `releasing.md` (`tools/release_build_macos.sh`). The commands here
are the ones used for v1.1.3 and build for the Mac they run on; the traps still apply.

`CaseZeroRecomp-macos-arm64.zip`, built at `bcaed0d`. The Release tree links **real SDL2**
and the **LGPL xma-only ffmpeg**, built on the Mac with the same flags as
`tools/build_sdl2.sh` / `tools/build_ffmpeg_lgpl.sh` (those two scripts assume Linux —
`nproc`, `.so` names — so they were run by hand into `~/cz/thirdparty/{sdl2,ffmpeg-lgpl}`).
Homebrew's `sdl2` is **sdl2-compat** and its ffmpeg is GPL; neither may ship.

```
cmake -S runtime -B runtime/build-release -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DXENON_ROOT=$HOME/cz/XenonRecomp -DXENOS_ROOT=$HOME/cz/XenosRecomp -DXLIVE_ROOT=$HOME/cz/XenonLive \
  -DCZ_FFMPEG_PREFIX=$HOME/cz/thirdparty/ffmpeg-lgpl -DCZ_SDL2_PREFIX=$HOME/cz/thirdparty/sdl2 \
  -DCZ_BUNDLE_RPATH=OFF -DCZ_SPLIT_DEBUG=OFF       # $ORIGIN and objcopy are Linux-only
ninja -C runtime/build-release -j4
tools/release_package_macos.sh                   # -> dist/CaseZeroRecomp-macos-arm64.zip
```

The script's header explains the layout. Four things the first package hit, each fixed:

1. **codesign refuses any non-code file in `Contents/MacOS`** ("code object is not signed
   at all", on `kbm_chips/`). Data lives in `Contents/Resources`
   (`HostPaths::ShippedDir()`, `b95db1a`), libraries in `Contents/Frameworks`.
2. **A universal DXC carries two rpath entries**; it is thinned to arm64 (half the size).
3. **Real SDL2 refuses `SDL_Vulkan_GetInstanceExtensions` after `SDL_Metal_CreateView`**
   ("The specified window isn't a Vulkan window"), which sdl2-compat had answered, so the
   package fell back to the readback present path: 65 fps, black window. The two
   extensions are named directly now (`bcaed0d`).
4. **A quarantined app is TRANSLOCATED** to a random read-only path when opened, and the
   root walk then cannot find `assets/` beside it. Players run
   `xattr -dr com.apple.quarantine <folder>` once (release notes, README). Notarisation
   (the paid account) is the real fix and was never bought.

Gates run: `codesign --verify --strict`; `--smoke` on the staged executable; a fresh
unzip with only the bundled MoltenVK (`VK_DRIVER_FILES`) through the whole first run
(extract, 1,367 shaders via the bundled DXC, overlays) to a rendered title screen;
`lsof` showing every non-system dylib loaded from inside the bundle; the operator played
it windowed. macOS has no `timeout` (use `perl -e 'alarm N; exec @ARGV'`), and SIP strips
`DYLD_*` variables through `/usr/bin/perl`, so `DYLD_PRINT_LIBRARIES` reads nothing there.

## Still owed (2026-12-19)

What is left on macOS, as of master `23de27e`. Every number in the log below was taken on
an M4 Pro, not on the original M1.

- **The M1 frame rate** (open item 0zk(b), ~40 fps at 1440x900 MSAA 2x on 8 GB) was never
  re-measured.
- **Present pacing does not always hold at the title screen** (the UNEXPLAINED entry under
  present pacing below): the same pair on the crowd route, then `CZ_VK_PRESENT_PACING=0`.
- **Two cz-draw items owe an idle-machine A/B/A** (`perf-plan-macos-cz-draw.md` items 2
  and 3, entries below): both campaigns ran on a loaded machine.
- **Memory growth in long play** is open; resolution changes are ruled out (entry below).
- **Notarisation.** v1.1.3's app is ad-hoc signed; players run
  `xattr -dr com.apple.quarantine` once (issue #8). It needs the paid account.
- **The gates on this platform (C.5)**, in part: the release gates (below) were run for
  v1.1.3, but the PM4 oracles and the A5 kernel-call gate have never run on a Mac (no
  Xenia captures there).
- A dev `.app` for Game Mode is not automated (entry below).
- **Present pacing must be re-measured on macOS** after it moved to all platforms
  (2026-12-21, `present-pacing.md` §6): the 60 fps / 120 Hz case against
  `CZ_VK_PRESENT_PACING=0`, the drag re-read, and a 60 fps cap on a 75/144 Hz external
  (now a fractional cadence, not a stand-down). It has since been built and run here, not
  measured.
- **Drawing the tiled scene once** (`CZ_PM4_TILE_ONCE`, ON by default since 2026-12-21,
  `tile-once.md`) is still owed its picture check here, and
  `python3 tools/crowd_bench.py tile-once` again on AC and an idle machine.

## Closed from the original owed list (end of project, 2026-10-14)

- **Gameplay on the Mac:** the operator played Still Creek on the M1 on 2026-10-10
  (picture, sound, keyboard and mouse); the crowd route is measured on the M4 Pro below.
- **DXC on macOS:** shipped in v1.1.3; the first run translates 1,367 shaders through
  the bundled DXC (Release section above).
- **The fence park:** done 2026-12-15 (first entry below).
- **Packaging (C.4):** the `.app` with bundled MoltenVK, SDL2 and ffmpeg shipped in
  v1.1.3, ad-hoc signed after strip (Release section above).
- **The XenonRecomp arm64 commit** is no longer local only: it is
  `patches/XenonRecomp/0014-arm64-real-fences-...patch` (with 0012), applied on a fresh
  clone per `patches/README.md`.
- **czwin had not built the heap-sizing and cube-clamp changes:** the v1.1.3 Windows
  artifact (built at `b3895ad`, after `1dfc48d`) carries both.

## Log since the project ended (2026-10-15 on)

Each entry is a change or a measurement, with its control arm and its numbers.

- **FIXED (2026-12-22): the release package was built for the build machine's own macOS.**
  `cz_runtime`, SDL2 and ffmpeg said 27.3 and the Vulkan loader 27.0, under a plist that said
  13.0 (gotcha 647). `tools/release_build_macos.sh` builds all of them, and XenonRecomp's
  static libraries, for 15.0, which is what the prebuilt DXC needs; the packager refuses
  anything newer. Checked here: the old tree is refused; the new archive, unzipped into an
  empty folder, unpacked the game (256 files), translated 1,367 shaders with 0 failures,
  loaded only its own libraries and drew the title screen. **Owed: a run on macOS 15 itself.**

- **FIXED (2026-12-21): a crash in MoltenVK's `vkQueueSubmit` when the frame rate is high**
  (fault address `0xC`, `MVKQueueFullCommandBufferSubmission`; gotcha 646). Parallel command
  recording reset its `queued` and `claim` counters every frame, and a guard worker reading
  them during the reset could claim the PREVIOUS frame's chunk. The new frame's own chunk then
  counted as done without being recorded, and its null command buffer was submitted. The
  counters now carry a frame epoch. Crowd route, uncapped, M4 Pro: the old build crashed in
  7 of 7 runs with parallel recording on, `CZ_PM4_TILE_ONCE` on or off, within ~16 s of the
  first press; the fixed one in 0 of 4, one of them a full benchmark; `CZ_VK_NO_PAR_RECORD=1`
  on the old build in 0 of 2. A temporary trace in the old code named the claim: `epoch 8241:
  worker 2 claims the chunk of 8240, then 8241 queues its own`. A long VSync session on the
  old build did not crash. The log line `refused a stale chunk claim` marks the race being
  met; the four fixed runs did not print it. **Not examined:** the shared-block pre-zero
  queue (`g_pzQueued` / `g_pzClaim`) resets its counters in the same way.

- **FIXED (2026-10-19, ALL arm64): the idle freeze, open item 0zk(a)** (`e9e0766`). The
  guest's kick site stores the write-pointer MIRROR, then `sync`, then CP_RB_WPTR, and the
  pump read the mirror, which is safe only under x86 TSO. On arm64 the mirror could be
  visible before the packets it covers, so the walk read ring memory the guest had not
  finished writing: on an M4 Pro the old binary failed 4 of 5 crowd runs (one truncated
  indirect buffer and guest null read, three freezes matching 0zk: the Draw Thread
  spinning in `sub_8283C6C8`, the pump caught up). The pump now reads CP_RB_WPTR with an
  acquire.

- ~~fence park / wait-any on macOS~~ — **the FENCE PARK is done (2026-12-15)**:
  `ParkOn`/`WakeOne` in `runtime/cpu/fence_wait.cpp` use `os_sync_wait_on_address_with_timeout`
  / `os_sync_wake_by_address_any` (macOS 14.4+, `__builtin_available`, older keeps the spin).
  Measured on an M4 Pro, windowed, crowd route, 3 runs a side alternating, 30 s each
  (`CZ_FENCE_PARK=0` the control): process CPU **3.82 -> 3.18 cores** (no overlap), frame
  median 9.0 ms both arms, GPU 6.1-6.3 ms both (it draws), mean and p99 within noise.
  Parks 6.7/frame: 2.0 woken, 4.6 "timeouts", 0.0 MISSED — a timeout with the fence still
  unpassed is a wait longer than the 1 ms bound that re-parks, not a lost wake; MISSED is
  the lost-wake count. Operator eye: no visual change. ~~**wait-any still spins on macOS.**~~
  **RETRACTED the same day, and so is this list's original "wait-any ... fall back to a paused
  spin": the wait-any never spun on macOS.** `WaitAnyBlock::WaitForChange` (kernel/imports.cpp)
  parks on a portable `std::condition_variable`, its pre-park spin `CZ_WAIT_SPIN_US` defaults
  to 0, and the per-object wake is ON wherever the two-core pump is (the Mac logs it: "two-core
  pump by default (12 physical cores)"). Only the fence wait lacked a primitive, and that was
  the futex-shaped compare-and-sleep, which a condvar cannot replace without a lock on every
  guest store.
- **SHIPPED (2026-12-15): MoltenVK encodes on its own queue — the largest macOS frame win
  so far.** MoltenVK converts the frame to Metal inside `vkQueueSubmit`, on cz-draw, and that
  was ~40% of cz-draw (the crowd's bound). `main.cpp` now sets
  `MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=0` at startup, before the loader can open MoltenVK;
  `CZ_MVK_SYNC_SUBMIT=1` is the control and the FIRST bisection for any wrong-texture report
  (the encode now reads command state after submit returns). Windowed crowd route, frames
  >= 8,000 draws, 3 v 3, same binary: cz-draw CPU 10.84/9.77/11.88 -> 6.60/6.33/6.75 ms,
  frame median 11.95/11.96/12.07 -> 9.05/10.00/9.94 ms, frames under 11.5 ms 21-40% ->
  75-81%, GPU unchanged ~7 ms, total CPU 3.2 -> 3.6 cores. Engagement proven by `sample` with
  no env var set: 427 of 447 encode samples on `DispatchQueue: MoltenVKQueue`, none on
  cz-draw. Picture verified by eye. The crowd is now bound by the GPU (~7 ms) and the guest's
  threads, not cz-draw — so earlier cz-draw-side numbers (the chunk-size A/B) predate this
  and need re-measuring.
- **SHIPPED (2026-12-15): three frames in flight on macOS.** The async encode above made a
  frame's submit-to-completion encode (~4 ms) + GPU (~7 ms), longer than cz-draw's ~6.6 ms,
  so with two slots cz-draw waited on the fence 2.1 ms a frame (`fenceUs`, which had read
  0.00 before). `vk_renderer.cpp` defaults `framesInFlight` to 3 on Apple only;
  `CZ_VK_FRAMES_IN_FLIGHT=2` is the control. Crowd route, frames >= 8,000 draws, 3 v 3 (both
  arms async): fence 2.10/2.14/2.18 -> 0.25/0.00/0.00 ms, frame median 9.05/10.00/9.94 ->
  8.04/8.08/8.94 ms, frames under 9.5 ms 42-54% -> 88-97%, p99 ~13-14 -> 11-12 ms, GPU and
  cz-draw unchanged, CPU 3.6 -> 3.9-4.3 cores. Picture verified by eye. Cost: one frame more
  latency (~8 ms). The crowd is now bound by the GPU (~7.2 ms) and the guest's threads.
  **Re-measured 2026-12-16** after present pacing, chunk 2048 and the rebuild hold (2-3-2,
  windowed crowd route, 1920x1080, MSAA 2x, ZOMBIE DETAIL 2.0, uncapped, frames >= 8,000
  draws): two slots median 11.01/11.03 ms, p99 15.1/16.1, 45-47% of frames over 11.5 ms,
  fence 3.0/3.1 ms; three slots 9.06 ms, p99 12.1, 2.2%, fence 0.39 ms (GPU ~9 ms a frame
  at these settings). Three stays; revisit only after a real GPU-time saving.
- **SHIPPED (2026-12-15, ALL platforms): the fall guard reads the clock on 1 firing in 64.**
  With cz-draw off the critical path the crowd's bound is the guest MAIN THREAD (92-94% busy
  in a `sample`; Draw Thread 55%, cz-draw 63-76%). Its one visible host overhead was
  `PumpFallGuard` (debug_tunables.cpp), hooked into the three-instruction getter
  `sub_825F9CF0` (4,581 callers), calling `steady_clock::now` on every firing: 3.76% of the
  Main Thread. Now every 64th firing (thread_local count) unless the guard is pinning a player.
  Measured: 3.76% -> 0.84% of the Main Thread (one remaining sample from the hook; the rest
  are lock/wait bookkeeping); frame time a null within the 1 ms grid (median 8.06/8.07 v
  8.04/8.08 ms, 2 clean runs v 3). Kept because the targeted work is gone from the bound
  thread (~0.25 ms/frame). `CZ_NO_FALL_GUARD=1` still turns the guard off entirely.
  To find the guest threads in a macOS sample (they are unnamed): Main enters through
  `__imp___xstart`; the Draw Thread's root is `sub_827D3898`; audio's is `sub_82883580`.
- **SHIPPED (2026-12-16): parallel-record chunks of 2048 on macOS.** Each chunk is its own
  dynamic-rendering instance; MoltenVK pays a render-pass begin/end per instance. Default
  `parRecChunk` is 2048 on Apple only; `CZ_VK_RECORD_CHUNK=512` is the control. Crowd route,
  frames >= 8,000 draws, under the async encode + 3 frames in flight: GPU 7.11-7.36 ->
  6.78/6.82 ms (the earlier pre-async 3 v 3 read -0.4 ms too), p99 11-13 -> 10.1/11.0 ms,
  frame median unchanged (the guest Main Thread is the bound). cz-draw's fence rose
  0-0.25 -> 0.66-0.87 ms with no frame cost; cause unexplained. A third 2048 run was slow
  END TO END (light frames too, 5.1 cores) — a machine-state outlier, excluded. This is GPU
  headroom, worth it at higher render scales; 4096 measured the same as 2048.
- **NULL, NOT BUILT (2026-12-16): parallel-record chunks as SECONDARY command buffers.**
  The idea: record each chunk into a secondary and run all of a pass's chunks with
  `vkCmdExecuteCommands` inside one rendering instance, so a chunk boundary stops costing
  a tile store + reload. MoltenVK 1.4.2 would do its part: `MVKCommandEncoder::encodeSecondary`
  (`MVKCommandBuffer.mm:470`) walks the secondary's commands into the CURRENT Metal encoder,
  with no end/begin. Nothing in `DoDraw` writes `R->cmd` while a pass is being captured, so
  the design was clean. It was priced first, and the price is too small to measure. The
  upper bound is `CZ_VK_NO_PAR_RECORD=1` (one instance per pass, the same GPU shape the
  secondaries would give), A/B/A on the crowd route, windowed, 1920x1080, MSAA 2x, ZOMBIE
  DETAIL 2.0, uncapped, frames >= 8,000 draws, GPU median per 500-draw band:

  | band | default run 1 | NO_PAR_RECORD | default run 2 |
  |---|---|---|---|
  | 10,000 | 8.42 ms (995 frames) | 8.62 (6,000) | 9.32 (9,948) |
  | 10,500 | 8.79 (553) | 8.82 (6,477) | 9.11 (1,241) |

  The two default runs disagree with each other by 0.3-0.9 ms. The control sits between
  them, and default run 1 is FASTER than it. The best estimate of the saving (control
  against the mean of the two defaults) is 0.13-0.25 ms, well inside that spread. At
  chunk 512 the same A/B read 0.66-0.71 ms. Chunk 2048 already removed most of the
  boundaries: a GPU capture found 4 splits a frame. Wall medians were 8.05 / 8.99 / 9.08 ms
  (run 1 also spent 12,305 frames parked in the 8,500 band, so the route itself varied).
  No code was written. The finding that remains: cz-draw's fence is 1.26-1.37 ms with
  parallel recording on and 0.35 ms with it off, at no frame cost, still unexplained (see
  the chunk-2048 entry). Revisit only if chunks get smaller again or the internal
  resolution rises a lot, since the store + reload grows with the attachment size.
- **SHIPPED (2026-12-16): VSync OFF means IMMEDIATE.** MoltenVK 1.4.2 advertises only FIFO
  and IMMEDIATE, never MAILBOX, so the swapchain's MAILBOX search found nothing and every
  macOS run presented FIFO whatever the setting said. On Apple, VSync off with no MAILBOX
  now picks IMMEDIATE (`CAMetalLayer.displaySyncEnabled = NO`); `CZ_VK_SWAPCHAIN_FIFO=1` keeps
  FIFO. With it the crowd frame is GPU-bound (gpuUs ~ wallUs ~ 9 ms at 10-11k draws).
- **SHIPPED (2026-12-16): the window is high-DPI.** Without `SDL_WINDOW_ALLOW_HIGHDPI` the
  drawable is the window's size in POINTS, so a Retina screen showed the frame at half its
  pixel density, stretched by the compositor (a default window: 1072x604 -> 2144x1208).
  `CZ_NO_HIGHDPI=1` is the control. Its consequence, fixed separately: SDL reports display
  modes and window sizes in points, so the desktop read 1147x745 on a 2294x1490 panel and a
  saved 2048x1152 was clamped to 720p at every launch; sizes are now scaled by the window's
  backing ratio.
- **SHIPPED (2026-12-16): MetalFX spatial upscaling, a settings row on Macs that run it.**
  `gpu/metalfx_upscaler.{h,mm}` is the only file that talks Metal; it reaches MoltenVK's
  objects through `VK_EXT_metal_objects`. A frame that upscales is submitted in two parts
  around a Metal encode on its own `MTLCommandQueue`, ordered by a timeline semaphore
  exported as an `MTLSharedEvent` (the header states the contract). Row values OFF / ON /
  QUALITY / BALANCED / PERFORMANCE (`metalfx=0..4`); the presets set the internal resolution
  to the window's aspect-fit size / 1.5, 1.7, 2.0, chosen once the drawable holds a size
  for 30 frames, not persisted, and floored on BOTH dimensions by what the renderer
  accepts (>= 720 high, >= 1280 wide, no narrower than 16:10) — the first build floored only
  the height, so PERFORMANCE asked a 16:10 window for 1152x720, was refused and silently did
  nothing. `CZ_VK_METALFX=1/0` overrides the row. Measured at 1280x720 into 2144x1208 on the
  crowd: 8.18 ms wall / 6.67 ms GPU against the blit's 8.62 / 6.82 — no measurable cost.
  Metal API validation (`MTL_DEBUG_LAYER=1`) over 45 s of QUALITY: 0 errors.
  **Leaving a preset keeps the window's size** (2026-12-16, found by `/code-review`): stepping
  the row from a preset to ON or OFF, or picking a resolution by hand while a preset is on
  (which steps it to ON), no longer resizes a windowed window to the resolution. The
  window-follows-resolution rule still applies to any other hand-picked resolution. Seen in
  play: QUALITY, then 2048x1152 picked by hand: the window kept its size. The operator chose
  this over following, since ON exists to upscale into a larger window.
  **The presets were REMOVED (2026-12-18).** MetalFX's spatial scaler has no quality setting,
  so QUALITY / BALANCED / PERFORMANCE were only render scales, and they read badly: the exact
  division gave sizes like 1468x826 that changed with every window size, and snapped to the
  standard ladder all three gave 1280x720 in a 1920x1080 window (seen in play). The row is
  OFF / ON (`metalfx=0..1`; a saved 2..4 loads as ON at the saved Resolution), and the rule
  above is now general: **while MetalFX is ON a windowed window keeps its size when any
  resolution is applied**, so ON upscales into whatever size the window is. With it OFF the
  window follows the resolution as before. The same change gave macOS a standard resolution
  list (`kStandardRes` in `host/settings.cpp`, the sizes that fit on the screen plus its own
  size) in place of the display's "looks like" scaled modes, which never include 1280x720.
  **Vulkan validation (2026-12-16, `CZ_VK_VALIDATION=1`, Homebrew `vulkan-validationlayers`
  1.4.363.0 via `VK_LAYER_PATH`) found three real defects, all fixed:** the encode-failed
  fallback blitted from an input image without TRANSFER_SRC usage (`vkCmdBlitImage-srcImage-00219`
  and `ImageMemoryBarrier-oldLayout-01212`, 2 -> 0 with the failure forced, both shown to fire
  with the fix reverted), and the device and texture exports were made from an instance and
  images not created exportable (`ExportMetalObjectsInfoEXT-pNext-06791` / `-06795`, 2 / 4
  -> 0). **What remains on an upscaled frame is EXPECTED, not a defect:**
  `vkQueuePresentKHR-pWaitSemaphores-03268` and `PresentInfoKHR-pImageIndices-01430` (20
  each). The present waits on submit B, which waits on a timeline value that METAL signals
  through the exported MTLSharedEvent; the layer sees only Vulkan, so to it that signal is
  never submitted and the image never reaches PRESENT_SRC. A spec-clean form would need a
  CPU wait on the Metal command before submitting B, which is the stall this design avoids.
  The remaining messages (`imageViewFormatSwizzle-04465`, `vkCreateDescriptorSetLayout-support-09582`,
  `topology-08773`) appear the same with MetalFX failing, and are not from this branch's code.
  **Memory is freed while MetalFX is not upscaling** (row OFF, or a window no larger than
  the internal resolution). Each frame slot holds its own input and output image — ~115 MB
  for three slots at a 3408x1917 output — and the first build only replaced them on a size
  change, never freed them, while the scaler kept its last two textures alive. A frame that
  takes the ordinary blit now frees its slot's images (its fence has been waited on) and
  calls `metalfx::Release()`, safe because a committed command buffer retains what it
  encoded; three frames after upscaling stops it is all gone, and the next upscaled frame
  rebuilds it. Each release logs `[metalfx] not in use: frame slot N released X MB`.
  Verified by switching the row live: every not-upscaling stretch logged three releases
  (14.3 and 17.7 MB a slot at those sizes) and QUALITY/BALANCED/PERFORMANCE rebuilt and
  upscaled after. The process footprint cannot show it: each release coincided with a
  live resolution change that reallocates far more.
- **REJECTED (2026-12-16): internal resolution below 720.** 960x540 for MetalFX rendered a
  pink sky even with the shadow pass kept inside the EDRAM image: the renderer's truncating
  `H/720` converters collapse the title's tiny luminance and downsample surfaces (1x1, 2x1,
  5x2) to zero rows. The 720 floor stays; going lower needs those surfaces kept at 720 scale.
- **SHIPPED (2026-12-16): present pacing at a capped frame rate.** The frame cap is a CPU
  timer that knows nothing about the display, so under FIFO a frame finishing near a
  refresh boundary showed a refresh early or late (the Metal HUD's red spikes). Each present
  now carries a `VK_GOOGLE_display_timing` target (MoltenVK: `presentAtTime:`) on a chain one
  cap period apart, anchored on measured present times and rebased with hysteresis. It
  engages only with VSync on and a cap that is a whole number (>= 2) of refreshes, so at 60 fps
  it runs on a 120 Hz panel and stands down on a 144 Hz one. 60 fps cap, 120 Hz: frames held
  exactly 2 refreshes 59-91% -> 98.8-99.8%. `CZ_VK_PRESENT_PACING=0` is the control,
  `CZ_VK_PACE_STATS=1` the histogram. **The refresh is re-read** (every 120 presents and on
  every swapchain rebuild): the first build cached it per run, so a window dragged to the
  144 Hz external stayed paced on the 120 Hz grid. Verified: the drag logged 144.0 Hz and
  pacing stood down (scheduled 0). Frames in flight are NOT the cause of the spikes (2 and 3
  measured the same), but pacing adds up to a period of latency — weigh the two together.
  **UNEXPLAINED (2026-12-16): the pacing does not always hold at the title screen.** Two
  75 s windowed runs idling at the title, 1280x720 internal into a 120 Hz window, 60 fps
  cap, `CZ_VK_PACE_STATS=1`, every present scheduled, few or no rebases. Frames held
  exactly 2 refreshes, per 1,200-present window: MetalFX off 99.4% / 99.7% / **73.7%**;
  MetalFX on 53.2% / 68.7% / 75.4%. Every bad window misses symmetrically (13-23% at 1
  refresh and the same at 3), so frames land either side of the target, not late. The
  drop shows with MetalFX off too, later in the idle, so MetalFX is not its sole cause,
  though it may make it worse. Found while checking a cleanup that cannot have changed
  the pacing; not investigated. Next step: the same pair on the crowd route, then a
  title-screen run with `CZ_VK_PRESENT_PACING=0` as the control.
- **SHIPPED (2026-12-16): the stream store mirror is off on macOS.** It twins the 1 GB
  cross-frame store in device-local memory so a discrete card does not fetch over PCIe; on
  unified memory it was a second 1 GB copy in the same RAM (footprint 4.6 GB, 3.2 GB of it
  graphics) and read ~0.2 ms of GPU against. `CZ_VK_STORE_MIRROR=1` restores it.
- **NOT the leak (2026-12-16): resolution changes.** `CZ_TEST_RES_FLIP=N` cycles the internal
  resolution every N frames. 120 s at the title: a fixed resolution held 3,568-3,589 MB
  (malloc flat at 782-783 MB); 66 live changes moved the footprint 3,521-3,635 MB with the
  size in force and malloc flat. The live apply frees what it replaces; the memory growth
  seen in long play is elsewhere and still open.
- **SHIPPED (2026-12-16): the settings panel on a Mac.** Titled MAC SETTINGS (PC SETTINGS
  elsewhere). The key hint and the footer wrap to the panel (50 characters at 12 px; the
  footers ran to 66 and were clipped at the border). DISPLAY MODE offers **WINDOW and
  FULLSCREEN only**, FULLSCREEN being SDL's desktop fullscreen (the macOS fullscreen Space;
  a saved `display_mode=2` loads as it): exclusive `SDL_WINDOW_FULLSCREEN` had no meaning to
  add on macOS and was broken three ways — each switch blocked the window thread ~1 s in the
  Space animation, the drawable read the full 2294x1490 panel (the notch area) while the
  layer stayed 1438/1232 so the swapchain rebuilt every frame (631 in a minute), and the
  display read in points emptied the resolution list. Windows and Linux keep three modes.
- **FIXED (2026-12-16, ALL platforms): one press stepped a panel row twice.** The title
  polls all four users every frame and users 1-3 reached the panel's pump with 0 buttons,
  clearing its single previous-buttons word, so a key still held read as a fresh press on
  user 0's next poll; only a 180 ms cooldown hid it. A macOS display switch stalls the
  window thread ~1 s, the key-up arrived late, and DISPLAY MODE stepped there and back ("it
  flickers and goes back"). Only user 0 pumps the panel now, and the cooldown is 50 ms (180
  swallowed quick taps). `[pcopt] display mode A -> B` logs each step.
- **Game Mode needs a real `.app` (2026-12-16).** macOS offers Game Mode to an app whose
  bundle declares `LSApplicationCategoryType = public.app-category.games`, in fullscreen.
  The release `CaseZeroRecomp.app` declares it. The bare dev binary does not, and an
  `Info.plist` linked into it (`-sectcreate __TEXT __info_plist`) did NOTHING. A hand-made
  dev `.app` (the binary copied in, that plist, ad-hoc `codesign`, `lsregister -f`) run with
  `CZ_ROOT=<repo>` did get it — `CZ_ROOT` because the assets walk (`kMaxWalk = 4`) does not
  reach the repo from `runtime/build/X.app/Contents/MacOS`, and `cz_defaults.env` is read
  after the root is resolved. Not automated. Its frame-time effect is unmeasured and
  expected small (the guest threads already run on P cores); its sure win is Bluetooth
  controller latency.
- **NULL, do not re-chase (2026-12-15): false sharing on `g_dfn`.** A crowd CPU sample put
  3.1% of `cz-draw` on `++g_flatCacheLookups` (`DoDraw`'s shader `Find`), which sat in the same
  128-byte line (`hw.cachelinesize`) as `g_dfn`, the device-command table the four recording
  workers read on every `vkCmd*`. `alignas(128)` on `DeviceCommands` — plus an escaped address,
  because without one the optimizer SPLITS `g_dfn` into thirteen globals and the padding
  vanishes (nm shows `g_dfn (.0)`..`(.12)`) — measured a null: 3 v 3 alternating windowed crowd
  runs, frames >= 8,000 draws, median 11.95/11.96/12.07 v 11.92/13.03/11.10 ms, `cz-draw` CPU
  9.8-11.9 v 10.3-12.2 ms, GPU -0.1 ms. The counter line's 3.1% -> 2.0% moved no more than a
  line the change cannot touch (the loop-constant copy, 3.9% -> 2.5%), so it is sample noise.
  Discarded. `cz-draw`'s own per-draw work has no single hot spot: the largest lines (a
  post-`UploadTexture` load 6.1%, the 32-dword loop-constant copy into a fresh shared block
  3.9%) are cache misses, not removable work. **The `sample`-to-line method** (it took three
  tries): `dsymutil cz_runtime -o x.dSYM` (atos gives no lines without it on macOS), then
  `atos -o x.dSYM/Contents/Resources/DWARF/cz_runtime` on symbol-start + the sample's offset;
  `nm` lists dozens of `DoDraw`-named helpers, so match the exact signature.
- **MEASURED (2026-12-18, master `a5df13f`, after register locals): the crowd frame is a
  serial chain, and `cz-draw` is still the stage to cut.** Windowed, Metal HUD, crowd route
  with a 60 s soak, 1920x1080, MSAA / VSync / MetalFX off, ZOMBIE and WORLD DETAIL 2.0 (via
  `CZ_SETTINGS_FILE`), uncapped, plus a 20 s `sample` of the process once draws reached 8,000.
  Read at 10,000 draws:

  | stage | ms/frame | idle |
  |---|---|---|
  | wall (mean) | 7.9-8.0 | |
  | GPU | 5.6 | fence wait ~0 |
  | `cz-draw` | 7.1 CPU | ~25% in a condition-variable wait for `cz-pump` |
  | `cz-pump` | ~3 busy | 62% napping on an empty ring |
  | guest Main Thread | 4.7 | 42% in `NtWaitForSingleObjectEx` |
  | guest Draw Thread | 2.9 | 58% parked on the fence (`os_sync_wait_on_address`) |

  No thread is saturated. The Draw Thread's fence word is written by `cz-draw` (a deferred
  store, released after the draws before it are recorded), `cz-draw` waits on the walk, and
  the walk waits on the ring the Draw Thread fills: each stage waits on the one before it, so
  every stage shows idle time and the frame is the length of the chain. **Sensitivity, A/B/A:
  `CZ_VK_NO_TEXMEMO=1` added +0.39 ms to `cz-draw` and +0.34 ms to the wall (7.91 / 8.03 ->
  8.31, per-window linear fit at 10,000 draws)**, so `cz-draw` work converts ~1:1 to frame
  time despite its idle share. One run an arm; a band mean over 10,000-10,600 draws in the
  frame trace does not resolve the difference (band composition differs between runs).
  `cz-draw` self time: `DoDraw` 22%, the texture bind path `UploadTextureUncached` 9.4% (all
  cache hits: 0 uploads a frame at the crowd), `UploadStream` 5%, memmove 3.8%,
  `CopyConstWindow` 2.2%, MoltenVK about 1% a symbol. The 9 ms GPU frame of the 2026-12-16
  capture was MSAA 2x; with MSAA off the GPU is not the bound. Next: per-draw lookup keys
  computed on `cz-pump` and carried in the `DrawRec` (`perf-plan-part122.md` §7 item 1).
  Scripts and logs: `~/DR2CZ-troubleshooting/remeasure-1218/`.
- **SHIPPED (2026-12-18): the frame command buffer's reset, off `cz-draw`**
  (`docs/perf-plan-macos-cz-draw.md` item 1). MoltenVK's `vkResetCommandBuffer` walks the
  ~10k recorded commands back to their type pools; it ran in `BeginFrame` on `cz-draw`
  (4.5% of that thread). Each frame slot now has its own command pool, and after a slot's
  submit the slot is posted to a `cz-cbreset` thread, which waits for its fence and resets
  the frame buffer plus that slot's parallel-record pools. A per-slot atomic decides by CAS
  which thread resets (`CbReset_Post` / `CbReset_Prepare` in `vk_renderer.cpp`).
  `CZ_VK_NO_ASYNC_CB_RESET=1` is the control arm (inline reset, per-slot pools kept);
  `CZ_VK_SHARED_FRAME_POOL=1` also restores the single pool. **A/B/A, one binary, three runs
  an arm alternated, `an.py` at 10,000 draws: `cz-draw` 7.30 -> 7.05 ms (−0.24, −3.3%), wall
  mean 8.22 -> 8.11 (−0.12)**; guest Main +0.21 and Draw +0.09, both inside the run-to-run
  spread (base Main per run 5.45 / 5.57 / 4.88). Base run 2 contributed only 3 windows at
  >= 8,000 draws, so the base fit leans on runs 1 and 3. The wall moved half the predicted
  −0.2 to −0.3. Counters at the crowd: ~2/3 of frames found the slot already reset, ~1/3
  found the helper mid-reset and waited for it (the fence signals late enough that the reset
  only partly overlaps), inline resets 3 a run (the first frames, before any submit).
  Picture: 0 pixel-hash mismatches over 1,368 matched frames of a title boot. Vulkan
  validation (Homebrew layer via `VK_LAYER_PATH`): no new messages, only the three
  pre-existing types listed above. `CZ_VK_FRAMES_IN_FLIGHT=1` runs without deadlock.
  Logs: `remeasure-1218/log_i1{base,new}{1,2,3}.txt`.
- **NULL, NOT COMMITTED (2026-12-18): a page filter in front of the resolve-snapshot lookup**
  (`docs/perf-plan-macos-cz-draw.md` item 2). A per-4 KB-page count of `R->snapshots` keys,
  kept by the map's emplace / erase / clear, let a fetch skip both `find`s when its page
  holds no snapshot. It engaged and was exact: 93.1% of lookups skipped at the crowd (75.2M),
  the 5.59M passed equal to the 5.59M fetches a snapshot served, the check arm
  (`CZ_VK_SNAP_FILTER_CHECK=1`) read 0 over a crowd run and all three campaign runs, and
  skipping the INCREMENT made it fire on every snapshot-served fetch (1,300,757; the plan's
  "skip the decrement" cannot fire, a lost decrement only makes the filter pass more).
  Picture: 0 mismatches over 1,371 frames. **A/B/A at 10,000 draws: `cz-draw` 7.79 -> 7.75
  (−0.04), under the 0.1 ms kill**; wall 9.26 -> 9.00. **Caveat:** the machine was loaded
  (load average ~15, a Virtualization.framework VM at ~120% CPU); the control arm read ~0.7
  ms slower on `cz-draw` and ~1.1 ms on the wall than item 1's campaign an hour earlier, and
  filter run 3 held only 3 windows above 8,000 draws. Recorded as NULL on that data by the
  user's choice; a re-run on an idle machine could still move it. The patch is kept at
  `~/DR2CZ-troubleshooting/remeasure-1218/item2_snap_filter.patch`; logs
  `log_i2{base,new}{1,2,3}.txt`, `log_i2check.txt`.
- **SHIPPED, SIZE NOT ESTABLISHED (2026-12-18): `cz-draw` publishes its replay progress
  less often** (`docs/perf-plan-macos-cz-draw.md` item 3). `Consume` did a release store of
  `g_tail` after every non-run record, so the line moved between `cz-draw` and `cz-pump` on
  every draw. Now a draw record publishes only when 4,096 dwords have passed since the last
  publish; stores (the run-ahead table asks whether D has LANDED a store), interrupts,
  swaps, shader binds and the end of every `Consume` still publish at once.
  `CZ_SPLIT_PUBLISH_EVERY=1` is the control arm; the `[split]` line now prints `tail pub
  N/frame`. Counters at ~10,500 draws: publishes 26,133 -> ~14,000 a frame, `wspace` 0 in
  every run, run-ahead 10.8-11.1 in both arms, waits on our store 22.6-47.8 (control) and
  31.3-37.6 (new), i.e. inside the control's own spread. Picture: 0 mismatches over 1,154
  frames. **The campaign is not admissible for the size.** It was stopped after four runs
  (the second new run cut short) on a loaded machine (a Virtualization.framework VM at
  ~100% CPU, load average 5 -> 28 during the campaign). `an.py` at 10,000 draws read
  `cz-draw` 8.58 -> 7.53 and wall 13.24 -> 9.81, but control run 1 held only 7 windows above
  8,000 draws and the control wall carries ±1.1 ms; a −1.05 ms `cz-draw` change is several
  times this item's whole profiled share (2.6%, ~0.18 ms), so it is load, not the item.
  Kept because it passes the kill on paper, its correctness counters are clean and it has a
  control arm; **owed: an idle-machine A/B/A**, with item 2's re-run. Not run here: the PM4
  oracles and the A5 kernel-call gate (no Xenia captures on this machine). Logs:
  `log_i3{base,new}{1,2}.txt`.
- **SHIPPED on the fork branch `perf/renderer-cpu-caches` (2026-12-21, all platforms):**
  `cz-draw` CPU cuts — `FlatCache` AoS layout, flat open-addressed pipeline table,
  two-way texture-slot memo (54.1% -> 56.8% served in an 18 s headless boot), single-lookup
  memo miss, `DrawCapture` filled in place, and first-sight texture decode moved onto the
  guard-pool workers from a per-job source snapshot and finalized before frame submit
  (`[texasync]`, control `CZ_VK_NO_TEX_WORKERS=1`; 20 s boot: 910 queued, 1,632 slot reuses,
  18/18 matched-frame pixel hashes identical). `CZ_VK_TEXMEMO_1WAY=1` and
  `CZ_VK_TEXMEMO_OLD_LOOKUP=1` are the other same-binary controls; details and the
  preliminary (loaded-machine, not-yet-admissible) campaign in
  `docs/perf-renderer-cpu-caches.md`.
- **FOLLOW-UP on branch `perf/texture-copy-path` (2026-12-21, all platforms):** finishes
  the texture upload path from PR #17. `CreateImage` runs on the decode worker (image
  allocator/counters serialized by one mutex), staging memcpy is a parallel worker task
  into the reserved staging slice (guarded before any copy command reads it), and a
  dedicated Vulkan transfer queue takes the copy submissions where a non-graphics
  TRANSFER family + timeline semaphores exist (`[texcopy] ON|OFF`,
  `CZ_VK_NO_COPY_QUEUE=1`); the frame submit waits on the timeline value. MoltenVK has
  only the graphics family, so Mac logs OFF and takes the same-queue fallback. Headless
  boot clean (911 async uploads, no failures); autoroute async vs sync 17/17 matched
  pixelHash. Copy-command recording/finalization stays on cz-draw at the batch flush
  (shared cache + submission ordering); Windows/Linux copy-queue validation is owed.

- **BRANCH `perf/skip-lr` (2026-12-21, all platforms): `skip_lr` is on.** The last
  register-local option (mflr/mtlr plus every call's 64-bit LR store suppressed) now
  runs with XenonRecomp patch 0018: `config/caller_lr.toml` tracks the eight behavioural
  hook targets and the recompiler closes them over tail branches, seeds indirect tails
  and keeps every `bctrl` store; 3,783 direct calls keep LR, 111,548 drop it (34,031 of
  159,394 static stores remain, 78.6% removed). Diagnostic `ctx.lr` reads print `n/a`
  under skip_lr via `runtime/cpu/caller_lr.h`; saved-LR stack walks say unavailable.
  Verification: `tools/verify_caller_lr.py`, options-off hazard gate (CLEAN: 0, 219
  local_sync entries unchanged), unlowered-switches 0 defects, dropped-branches clean,
  `--smoke` OK, headless boot clean, selftest `CZ_CALLER_LR_SELFTEST=1` OK (real
  XamGetSystemVersion / online-ready / GetUserPlayer hooks + GuestCall stale clear),
  live zombie-heap/FOV/camera-capture logs, picture parity 18/18 matched frames
  identical pixelHash across base/new async/sync. Record: `docs/register-locals.md`
  step 3. Measurement: Windows x64, headless 1920x1080 crowd route, 3 runs/arm alternated (11-12 windows at
  >=8,000 draws each): binary -1.50 MB (-4.8%); guest Main 8.91?1.54 -> 8.71?0.19 ms,
  Draw 5.82?0.83 -> 6.05?0.36, cz-draw 17.94?2.35 -> 18.48?1.02, fence wait 15.22 -> 16.05,
  wall median 19.60 -> 20.30, p99 34.31 -> 37.12. This desktop was not idle and the base
  arm spread 7.08-10.15 ms guest Main (A1 outlier), so the clean-machine guest saving is
  **owed / not established**; the wall/p99 are null, as predicted for a cz-draw-bound frame.. Not built/run here: macOS/Linux, co-op
  two-instance play, Xenia-capture gates.

- **Device pick: MoltenVK by driver id, not by loader order (2026-12-22).** The renderer
  took the first device the Vulkan loader listed. Homebrew's Mesa registers KosmicKrisp and
  llvmpipe beside MoltenVK, and with Mesa 26.3.2 KosmicKrisp was listed first; it does not
  advertise `VK_KHR_portability_subset`, which the renderer enables on every Mac, so
  `vkCreateDevice` returned -7 (`VK_ERROR_EXTENSION_NOT_PRESENT`) and the window stayed
  blank. On Apple the pick is now the device whose `driverID` is
  `VK_DRIVER_ID_MOLTENVK`, when one is listed; `VK_DRIVER_FILES` still restricts the list.
  Check: `[vk] driver: MoltenVK` in the log.
