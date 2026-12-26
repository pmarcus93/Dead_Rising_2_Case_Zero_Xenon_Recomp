# Case Zero Recomp Forward — project guide

Static recompilation of the Xbox 360 XBLA title **Dead Rising 2: Case Zero** (Capcom /
Blue Castle Games, 2010) with **XenonRecomp** + **XenosRecomp**, hedge-dev's recompiler
pair (the one UnleashedRecomp uses).

**State (2026-12-22).** The original project ended at **v1.1.3** (2026-10-14); its
maintainer's hand-off is **`docs/final-state.md`** (what shipped, how each download was
built, what is open). This repository is now **Case Zero Recomp Forward**, a fork that
continues the port on every platform and numbers its releases from **v1.2.0**.
`CHANGELOG.md` is what each release brings, `VERSION` the current number,
`docs/releasing.md` how a release is made; `final-state.md` §0 lists what the fork changed
and `docs/macos-build-setup.md` is the macOS per-change record. A change a player would
notice gets a `CHANGELOG.md` line in the same pull request. **No online functionality is
planned** (co-op, XenonLive): the inherited code stays, but do not advertise or extend it. `gh` picks the ORIGINAL
repository here: always pass `-R pmarcus93/<repo>`.

Machines named in the docs (`czwin`, `czmac`, `czamd`) were the original maintainer's
hardware, and "operator" means that maintainer playing the game. The per-session journal
that used to live in this file is `docs/port-history.md`; superseded hand-offs and plans
are in `docs/archive/` (its README says what is there).

## Read first

1. **`docs/final-state.md`** — the hand-off, and §0 the fork's state.
2. **`docs/open-items.md`** — opens with the audited status table: every open item, its
   state and its record.
3. **`docs/gotchas.md`** — the numbered transferable ledger (640+ entries). Every
   "gotcha N" in the code and the docs resolves here. Read it before making a
   measurement claim, adding an instrument, believing a zero, or trusting a number an
   earlier session wrote down.
4. **`docs/xenia-capture-analysis.md`** — the numbered findings ledger and the authority
   on any measured number: where another doc disagrees with it, it wins.
5. Per platform: **`docs/macos-build-setup.md`** (the macOS runbook, what is still owed,
   and the log of every macOS change), **`docs/windows-build-setup.md`** (three
   compilers, one per target, none interchangeable), `docs/releasing.md` (how a release is
   made), `docs/release-plan.md` (the original plan; §9 is the execution record).

Then, by subject (all under `docs/`):

| subject | doc |
|---|---|
| performance (macOS) | `perf-plan-macos-cz-draw.md`, the log in `macos-build-setup.md` |
| performance on many cores (Windows, 2026-12-23) | `perf-more-cores.md` |
| performance (the original project's to-do) | `perf-plan-part122.md` §7 |
| drawing the predicated-tiled scene once (on by default) | `tile-once.md` |
| present pacing (all platforms, fractional refresh ratios) | `present-pacing.md` |
| recompiler register locals and their hazard gate | `register-locals.md` |
| recompiler patches | `../patches/README.md`, `xenonrecomp-upstream-bugs.md` |
| every env var and control arm | `instruments.md` |
| how to judge a change (A/B, noise floors, picture checks, PM4 oracles) | `measurement.md` |
| renderer architecture | `d3d-translation-plan.md`, `phase5-notes.md` |
| runtime bring-up findings | `phase1-notes.md`, `phase3-notes.md`, `phase-av-notes.md` (sound, cinematics) |
| co-op (XenonLive) | `coop-plan.md` |
| detail settings (ZOMBIE / WORLD DETAIL, LOD census) | `lod-and-quality-options.md` |
| lighting / exposure | `lighting-plan-part120.md`, `phase5-notes.md` §6fb-§6fe |
| RT shadows (parked) | `rt-remix-plan.md`, `rtx-remix-prior-art.md` |
| the launcher and the in-game settings panel | `settings-menu.md` |
| speedrun interface | `speedrunning.md` (the handout), `speedrun-block.md` (the record) |
| Steam Deck | `steam-deck-plan.md`, `steam-deck-testing.md` |
| iPad (experimental) | `ipad.md` |
| formats | `big-archive-format.md`, `xtr-decoder.md` |
| captures | `xenia-capture-requests.md`, `../Xenia logs/Xenia_Run_Content.md` |
| what transfers to another port | `reusability.md` |
| the session-by-session history | `port-history.md` |

**`docs/speedrun-block.md` is the only external contract this port has.** A runner's
load remover reads 256 bytes at host `0x0000435A00000000` (magic `CZSPDRN1`, v1). Do not
move that address and do not change a v1 offset's meaning; new fields come out of the
reserved tail.

## Sibling ports (the playbook)

This was the third game ported with this pipeline in the original workspace. The two
before it hold the reusable methodology and many of the gotchas: `Fable2XenonRecomp`
(the deepest) and `Asuras_Wrath_Xenon_Recomp` (which proved the template transfers).
Dead Rising 2: Case West (same engine, same studio) was planned next and will not be done
here; `docs/reusability.md` is what would transfer.

New in this port, because it was the first XBLA (not disc) title:
- `tools/extract_stfs.py` — STFS/SVOD container reader (no ISO, no `extract-xiso`). The
  runtime also extracts in-process on first run.
- `tools/xex_image_dump.cpp` + `build_xex_image_dump.sh` — the offline image through
  XenonRecomp's own loader (this XEX is LZX-compressed; `decrypt_xex.py` cannot read it).
- `tools/find_save_restore.py` — structural save/restore ladder scan.
- A XenonRecomp patch for the **devkit AES key**.

UnleashedRecomp is GPLv3, so it is a **structural reference only**; guest structs come
from XenonRecomp's `XenonUtils/xbox.h` (MIT).

## The gotchas that bite most often

One-liners; each is a summary, not the entry. Read the entry in `docs/gotchas.md`.

3.  **A zero is a detection failure, not a fact.** XenonAnalyse found zero jump tables
    here; our scanner found 234.
5.  **Kernel stubs must fail honestly, never fake success** — and a stub that returns an
    error but leaves its out-parameter untouched is worse than none (59, 201).
7.  **A probe expensive enough to stall the game manufactures the stability it reports.**
    Every instrument needs its own control (151, 223).
13. **A capture request, a plan and your own status note all have a shelf life.** Re-read
    them against the current ledger before believing their conclusions.
25. **A grep that cannot match is not a clean result.** Check the emitter first (109: a
    capped or thinned log line is not a count).
30. **A test that has never failed has not been shown capable of failing.** Break the
    implementation on purpose and confirm it screams (94, 158).
50/51/86. **A rate measured once is a fact about that afternoon; the control is the old
    binary run NOW.** 159: a bimodal arm makes every single-run claim a coin flip.
133/127. **One frame of an animated scene is ONE SAMPLE** — for looking as much as for
    measuring.
172/268. **A retirement is only as good as the oracle it was measured on — and your own
    stub is an oracle.** Re-ask earlier A/Bs whenever an upstream defect is fixed.
267. **A guest structure handed to a DMA device holds PHYSICAL addresses.** Cost this port
    its audio for 28 parts. Print the destination on every file-IO trace.
190/103. **A gate that needs a human is a capture request in disguise.** Extend the arm
    until it is not (222: ask what the worst case renders).
237/238. **A mean frame time measures this title's vblank pacing floor, not your change**
    — read medians and the share of frames pinned to a 16 ms multiple. And a profiler
    column that falls to zero is not a saving until you find where the work moved.

Two more that matter on macOS: **x86 TSO hides missing barriers** (XenonRecomp patch 0014
lowers `lwsync`/`eieio` to real fences on arm64, and `e9e0766` fixed a ring read that
relied on TSO), and **a frame-time A/B on a loaded machine is not admissible** (two of
the cz-draw items in `macos-build-setup.md` owe idle re-runs for that reason).

## Shared-decode cross-checks (inherited from Fable 2)

Both checked in this repo and correct: the fetch-constant SIZE field is
`(fdw1 >> 2) & 0xFFFFFF` (`gpu/xenos.h`, gotcha 110), and `num_format_all` integer
fetches deliver the integer as its own value (via `USCALED`/`SSCALED`, gotcha 122).

Do not chase: 8-in-32 endian on all fetches; `exp_adjust` zero everywhere; and the
`yxwz` destination swizzle on 16-bit fetches **is the complete correction** — part 37
proved a texcoord swap mask double-compensated it (the striped materials, gotchas
291-292). Publish no texcoord swap mask; `CZ_VK_TEXCOORD_SWAP=1` is the control arm.

## Layout

- `config/CaseZero.toml` — XenonRecomp's main config: helper addresses, the register-local
  options, and function overrides from three sources that **merge, never replace** each
  other: switch-tail repairs (`fix_switch_function_bounds.py`), coverage-recovered entry
  points (`coverage_to_function_overrides.py`), truncated-function widenings
  (`find_dropped_branches.py --widen`). Regenerating any from a stale `ppc/` silently
  under-reports; rebuild `ppc/` from the committed config first.
- `config/CaseZero_switch_tables.toml` — 232 jump tables from `tools/find_jumptables.py`.
- `config/local_sync.toml`, `config/local_register_accepted.txt` — the register-locals
  sync list (solved by the hazard tool, never hand-written) and the accepted list.
- `assets/package/` (the XBLA package), `assets/game/` (unpacked: `default.xex` + `data/`),
  `assets/game/default_image.bin` (the loaded image) — all gitignored, copyrighted.
- `assets/shader_spv/` — the SPIR-V shader cache, gitignored, built by the runtime.
- `ppc/` — generated C++ (gitignored; ~57,800 functions, 228 TUs).
- `patches/` — the XenonRecomp (18) and XenosRecomp (23) patches with their base commits.
  Without them the generated code and the shaders are wrong.
- `tools/` — analysis and release scripts; each opens with a docstring saying why it
  exists. `gdis.py` (the guest disassembler) is usually the first stop for what the
  title's own code does; `import_call_sites.py` for implementing a kernel import (the
  capture has no return values, so the consuming guest code is the spec).
- `runtime/` — the host runtime (`cz_runtime`):
  - `main.cpp` — image load, header publish, import resolution, guest entry; `--smoke` is
    the link gate. On Apple it sets the MoltenVK config before the loader opens it.
  - `cpu/` — timebase (49.875 MHz, force-included over `ppc/`), guest threads, crash
    report, fence wait (parks on a futex / `os_sync_wait_on_address`), the detail
    settings (`crowd_lod.cpp`, `world_lod.cpp`), the speedrun block.
  - `kernel/` — the kernel HLE (`imports.cpp`, written in A1's call order), memory and
    heaps, VFS and file imports, save content (`content.cpp`), audio/XMA (`audio.cpp`),
    co-op glue. The generated `import_stubs.cpp` returns honest failures.
  - `gpu/` — the PM4 command processor (`pm4.cpp`), the pump split (`pump_split.cpp`:
    the walk on `cz-pump`, every renderer call on `cz-draw`), the Vulkan renderer
    (`vk_renderer.cpp`; its header comment transcribes the translated-shader interface),
    the runtime shader translator, MetalFX (`metalfx_upscaler.mm`, the only file that
    talks Metal). `xenos.h` holds register indices and format codes with their layouts.
  - `audio/` — ffmpeg XMA2 decode and the SDL device.
  - `host/` — window, input, launcher, settings panel, first-run checks
    (`first_run.cpp`), paths (`host_paths.cpp`: one root, derived from the executable;
    `CZ_ROOT` overrides), overlays, bug reports.
- `Xenia logs/` — captures (gitignored except `Xenia_Run_Content.md`, the index).
- `~/DR2CZ-troubleshooting/` — outside the repo on purpose: screenshots, frame dumps,
  `ucode-dumps/`, measurement logs. Pruned periodically, so a capture path cited for a
  closed item may be gone.
- Sibling checkouts: XenonRecomp and XenosRecomp with `patches/` applied, and XenonLive
  (public, `wivi514/XenonLive`, required at configure time). CMake finds them through
  `-DXENON_ROOT`, `-DXENOS_ROOT`, `-DXLIVE_ROOT`.

## Commands

Unpack the game once (the runtime also does this itself on first run;
`CZ_NO_STFS_EXTRACT=1` is the off switch):
```
python3 tools/extract_stfs.py "assets/package/58410A8D/000D0000/<hash>" -o assets/game
./tools/build_xex_image_dump.sh
./tools/xex_image_dump assets/game/default.xex assets/game/default_image.bin
```

Regenerate the recompiled C++ (`ppc/` must exist or XenonRecomp segfaults in `fwrite`):
```
mkdir -p ppc && cd config && <XenonRecomp>/build/XenonRecomp/XenonRecomp \
    CaseZero.toml <XenonRecomp>/XenonUtils/ppc_context.h
```
The log must have zero `jump outside function` and zero `ERROR:` lines (patch 0016: a
function falling through into no function).

**The recompilation pipeline runs in this order**, regenerating `ppc/` between steps,
because each step's evidence is valid only against a current `ppc/`:
```
python3 tools/find_jumptables.py assets/game/default_image.bin -o config/CaseZero_switch_tables.toml
python3 tools/coverage_to_function_overrides.py ...        # needs the coverage traces
python3 tools/fix_switch_function_bounds.py --apply
python3 tools/find_dropped_branches.py [--prune | --widen]  # not optional after any function-list change (gotcha 28)
python3 tools/find_unlowered_switches.py                    # a GATE: exit 1 = a real defect (gotchas 53-55)
python3 tools/find_local_register_hazards.py                # the register-locals gate (register-locals.md)
```
Use our jump-table scanner, never XenonAnalyse (gotcha 3).

Build the runtime (clang; SDL2, Vulkan and ffmpeg are all required at configure time,
because each one missing would present as a game defect rather than a build error):
```
python3 tools/gen_import_stubs.py                 # after any change to the import set
cmake -S runtime -B runtime/build -G Ninja [-DXENON_ROOT=... -DXENOS_ROOT=... -DXLIVE_ROOT=...]
cmake --build runtime/build
./runtime/build/cz_runtime --smoke
```
macOS specifics (Homebrew packages, `-j` limits, the release tree with real SDL2 and the
LGPL ffmpeg): `docs/macos-build-setup.md`. Windows: `docs/windows-build-setup.md`
(XenonRecomp needs `-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL`).

The shader cache: the runtime builds the pixel half from the disc banks on first run and
translates vertex shaders at first sight (`cz_runtime --build-shader-cache` by hand).
The dev pipeline and its gates:
```
tools/build_shader_spv.sh <ucode-dir> assets/shader_spv
python3 tools/shader_dim_census.py            # two-sided; exit 1 = a real defect
python3 tools/rt_world_xform_census.py        # every cached VS has an RT transform entry
grep -c "no translated shader" run.log        # must be 0, and it fires only for shaders a run binds
```
Compare cache NAMES, not counts, after a rebuild. Keep ucode dumps in
`~/DR2CZ-troubleshooting/ucode-dumps`, never under `/tmp`. Put `CZ_SHADER_DUMP=<dir>` on
any run that might reach new ground. A missed blob can be recovered from the live process
(`process_vm_readv` or `gdb dump memory` at the `[imload]` address; the FNV-1a hash must
match).

Look inside the `.big` archives (146 archives, 12,481 entries, 1,671 compressed):
```
python3 tools/big_list.py --all --find <name>
python3 tools/big_list.py <a.big> --extract <name> --out DIR    # writes the STORED bytes
./tools/build_big_decompress.sh && tools/big_decompress <in> <out>
```

Reach gameplay and a crowd through the title's own DebugJump screen (event-anchored, so
reproducible; `WAITJUMP` holds the sequence until the screen is up):
```
(cd runtime/build && CZ_VKDRAW=1 CZ_DEBUG_MENU=1 CZ_FAKE_START_MS=8000 \
  CZ_FAKE_PRESS_SEQ=F2,START,WAITJUMP,NONE,DOWN,A,NONE,NONE,A,NONE,A,NONE,NONE,NONE,NONE \
  CZ_VK_FRAME_STATS=/tmp/out.txt ./cz_runtime > /tmp/out.log 2>&1)
```
`DOWN` once selects Case 0-2 (outside, ~7,400 draws). Add `CZ_AUTOCHUCK=EXPLORER` for an
unattended roam. **`tools/part80_crowdroute.sh` (route `config/part80_crowd_route.seq`)
replays a fixed crowd route at 9,000+ draws and is the route for any CPU A/B.**
`CZ_NO_WINDOW=1` runs headless. Synthetic input manufactures progress, so none of these
is a gate configuration (gotcha 78). Check the draw count before trusting anything
measured off a run.

Gate against hardware — **both captures, always** (A1 is the boot-sequence authority, A5
the synchronisation surface, and A5 is not a superset of A1):
```
python3 tools/kernel_call_diff.py --xenia "Xenia logs/A1_boot_title_fullgame/cz_run1.log" --ours run.log
python3 tools/kernel_call_diff.py --xenia "Xenia logs/A5_highfreq_boot/cz_run5.log" --ours run.log --include-high-frequency
```
Run the PM4 oracles after any command-processor change (`docs/measurement.md`; exit 1 =
we would desync on a real stream). Quote A5; A1's strict-prefix gate is bimodal.

Release artifacts (**`docs/releasing.md`** is the procedure, `docs/release-plan.md` the record; the gates are not optional — the first bundle
passed every static check and died on its first instruction, gotcha 485): Linux
and Steam Deck `tools/release_build_linux.sh` (podman, or Docker on a Mac), which runs
`release_build_oldbase.sh`, `release_build_steamdeck.sh`, `release_package_linux.sh`,
`release_package_appimage.sh` and `release_gate_clean_container.sh`; Windows
`tools/release_package_windows.ps1`; macOS `tools/release_build_macos.sh`. `tools/release_check.sh` before building,
`tools/release_publish.sh` for the draft on GitHub.

## Instruments

**The full catalogue is `docs/instruments.md`**: every environment variable the runtime
reads and, for each control arm, what it is the control for. All are off by default and
free when off. The ones reached for most:

```
CZ_VKDRAW=1              the renderer (the shipped cz_defaults.env turns it on)
CZ_VK_PROFILE=N          CPU time by phase every N s, plus the pump line. Phases are
                         exclusive since part 20; `perf`/`sample` win where they disagree
CZ_VK_GPU_PASSES=1       GPU time split by region, residual first
CZ_VK_FRAME_STATS=file   one line per presented frame (costs ~3 ms a frame: say so)
CZ_VK_FRAME_DUMP=dir     every 64th frame as a PPM;  CZ_VK_SNAP_DUMP=dir  every resolve of one frame
CZ_VK_VALIDATION=1       Vulkan validation;  CZ_VK_SYNC_VALIDATION=1  sync validation (gate: 0 hazards)
CZ_RING_TRACE=1          the ring and the GPU/CPU hand-off (`truncated=0` is a gate)
CZ_WAIT_TRACE=1          name any infinite wait that outlasts 5 s
CZ_FILE_TRACE=1          every open/read, including the not-founds
CZ_GUEST_LOG=1 + CZ_GUEST_DIAG=1   the engine's own debug printf (diagnostic only: never quote a frame time from it)
CZ_NO_XMA_DECODE=1 / CZ_NO_AUDIO_OUT=1   the controls for sound
CZ_SHADER_DUMP=dir       capture new shader microcode
CZ_DEBUG_MENU=1 / --debug-menu   F2 DebugJump, F4 the debug submenus
CZ_SETTINGS_FILE=path    read and write another settings file
```

Defaults that ship ON carry a `=0` or `NO_` control. For a picture complaint the
first bisections are `CZ_MVK_SYNC_SUBMIT=1` (the macOS async encode),
`CZ_VK_NO_TEXMEMO=1` / `CZ_VK_FULL_SHARED_ZERO=1`, `CZ_VK_SNAPSHOT_ANY_FORMAT=1` (a
texture showing a captured scene, issue #21), `CZ_VK_NO_DEFERRED_CLEAR=1`,
`CZ_VK_NO_PAR_RECORD=1`, `CZ_VK_NO_STORE_MIRROR=1`, `CZ_PM4_TILE_ONCE=0` (the scene drawn
once instead of per tile: anything wrong on the right half), and `CZ_VK_NO_WIDE_FILL=1` (a
stretched full-screen element on a wide screen). `instruments.md` has each one's record.

## The recompilation contract (same as Fable 2 and Asura's Wrath)

- Every guest function becomes `PPC_FUNC_IMPL(__imp__sub_XXXXXXXX)` taking
  `(PPCContext& ctx, uint8_t* base)`.
- Guest 32-bit addresses index into `base`; `PPC_LOAD/STORE_*` swap endianness.
- Hooks: define a strong `PPC_FUNC(sub_X)` calling `__imp__sub_X(ctx, base)` before/after.
- The register-local options are ON: CR, CTR, XER and the non-argument and
  non-volatile registers are C++ locals, not `ctx` fields. Code that reads a register
  its caller left live (finally blocks, split halves, trusted helpers) is listed in
  `config/local_sync.toml`, solved by `find_local_register_hazards.py --emit-sync`
  (`register-locals.md`). LR is still written, because hooks identify callers by it.

## Game intel

- **Package:** XContent `LIVE`, content type `0x000D0000` (Arcade Title), STFS, 256 files,
  825 MB, title ID `58410A8D`.
- **XEX:** base `0x82000000`, entry `0x825D9F30`, image size `0xB40000`, `.text 0x82150000
  + 0x873564`; encryption 1 (**devkit key**), compression 2 (**LZX**); 244 imports.
- **Engine:** Blue Castle's in-house engine, shared with Dead Rising 2 (the image still
  names DR2's zones). Havok physics, XMA audio, an in-house CrowdEngine. **No Bink**: a
  cinematic is an in-engine scripted scene (`data/cinematics/cinematics.big`), finding 7.
- **Assets:** `.big` archives (format cracked, `big-archive-format.md`), `.bct` textures,
  `.bcf` fonts. At least one path is built at runtime (`anm_%s.big`), so the VFS takes
  arbitrary paths.
- **Shaders ship on disc** (`data/shaders/deadrisingprologue-*.big`) as raw Xenos
  microcode inside each object (PS 335 of 335 verbatim); vertex shaders are patched at
  load, so the runtime translates those at first sight.

## Ground truth

All captures are the full game (`license_mask = 1`; the default 0 boots the **trial**,
which differs measurably) on an instrumented Xenia fork: **A1** boot to title + shader
dump, **A2** gameplay, **A3** save round trip, **A4** title idle, **A5** A1 with
high-frequency logging (the `.big` read oracle: `NtReadFile` is invisible at plain L3),
**B1/B1b/B2** GPU `.xtr` traces, **C1/C2** function coverage, **E** screenshots, and the
R2-R6 world traces. Index: `Xenia logs/Xenia_Run_Content.md`. There is no outstanding
capture request.

## Conventions

- No copyright/licence headers in new files.
- **Commits and pull request titles follow
  [Conventional Commits](https://www.conventionalcommits.org/)**: `type(scope): summary`,
  for example `fix(gpu): ...`, `perf(pump): ...`, `docs: ...`. Commits before 2026-12-25
  do not.
- **Commit messages and pull requests carry no AI attribution** (no assistant
  `Co-Authored-By` trailer, no "Generated with" line). One commit per independent change.
- **Document everything** in `docs/` for an outside reader, so someone porting a
  different Xbox 360 game can lift the technique: say what the idiom or format was, not
  just what changed.
- **Comment code for humans.** Every tool opens with a docstring saying why it exists;
  inline comments explain the non-obvious bit-twiddling and every deliberate exclusion.
  Generated config files say which tool produced them and how to regenerate.
- **Retract in place.** When a finding turns out to be an artifact, say so where it was
  claimed and explain the artifact. A closed item keeps a one-line resolution and a
  pointer to its record.
- Keep the numbered ledgers' entry numbers stable (`gotchas.md`,
  `xenia-capture-analysis.md`): the code cites them.

### Evidence rules (non-negotiable)

- **Measure before inferring.** A hypothesis about guest behaviour is tested against a
  census over the image, the shader bank or a capture, never argued from documentation
  or model knowledge. Report counts, not impressions.
- **One change per experiment**, each with its own commit and its own verification.
- **State the prediction before running it.** Every fix commit records the falsifiable
  claim it makes.
- **A/B admissibility.** Two configurations are comparable at matched indices only if
  they are two states of ONE renderer producing the SAME draw set. Same-binary arms,
  alternated, several runs a side, the null comparison first.
- **Refutation by compensation beats refutation by absence.** When a mechanism is real
  but compensated elsewhere, record both (`phase5-notes.md` §6n).
- **An untrusted path is not an oracle.** Diff only against a validated subsystem (Xenia
  traces, read for the FIRST divergent operation; the Fable 2 port for shared decode),
  and re-ask whenever an upstream defect is fixed.

### Things not to do

- Do not extract a library from this port alone, or build abstractions "for later".
- Do not bundle independent fixes into one commit.
- Do not treat documentation or prior model output, this file included, as ground truth
  over a census. Every number here has a shelf life (gotcha 13).
- Do not add speculative Xenos coverage: an unsupported packet, format or import fails
  LOUDLY with its identifier (gotcha 5).
- Do not copy external code before its licence is recorded.
- **Do not delete the PM4 command processor.** It is the boot engine and the same-binary
  control arm for the D3D translation arm. An outside "constitution" document says this
  port has no command processor; that is wrong about this repository. Its other
  superseded claims: tiles here are left/right 640-wide halves (not bands), and "force a
  single tile, ignore predication" exists as `CZ_PM4_NO_PREDICATION=1` and is destructive
  (`phase5-notes.md` §6v).
