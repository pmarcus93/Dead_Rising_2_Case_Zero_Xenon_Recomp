# XenonRecomp's register locals: what was turned on, how it was gated, what it bought

Started 2026-12-18 on the macOS work (M4 Pro), branch `perf/register-locals`. Every
recompiled guest function had been reading and writing every guest register through
the shared `PPCContext` struct since day one: the config's eight optimization options
said *"OFF until a run works"* and nobody turned them on after the game ran. Part 116
had already named the consequence without naming the switch: the recompiled code is
memory-shaped (every register is a field in memory, and the compiler must assume any
guest store through `base` may alias it), which is why PGO, ThinLTO and -O3 measured as
nulls on it.

## The options

Each moves a group of guest registers into C++ locals (`cr6` instead of `ctx.cr6`).

| option | registers | status |
|---|---|---|
| `cr_as_local` | CR fields | **ON** (step 1) |
| `ctr_as_local` | CTR | **ON** (step 1) |
| `xer_as_local` | XER (CA; SO is never written in this image) | **ON** (step 1) |
| `reserved_as_local` | the lwarx/stwcx. reservation | **ON** (step 1) |
| `skip_msr` | stops emitting mfmsr/mtmsrd | **ON** (step 1) |
| `non_argument_as_local` | r0, r2, r11, r12, f0, v32-v63 | **ON** (step 2, with local_sync) |
| `non_volatile_as_local` | r14-r31, f14-f31, v14-v31, v64-v127; also elides the save/restore ladder calls | **ON** (step 2, with local_sync) |
| `skip_lr` | stops writing LR on every call | **ON** (step 3, with `caller_lr_file_path`; patch 0018) |

## The hazard, and the gate: `tools/find_local_register_hazards.py`

A local starts at zero in every function and is private to it. Code that follows the
ABI never notices. Code that does not computes with a zero and says nothing:

* **H1**, a read before any write on a path from entry: a fragment of a larger function
  entered with the parent's registers live, or a helper with a private convention.
  Measured instance: `__savefpr_N` / `__savevmx_N` take their stack address in **r12**.
  With `non_argument_as_local` alone, every function that saves FPRs or VMX registers
  would store them through a stale r12. `non_volatile_as_local` stops emitting those
  calls, so the two options must be turned on together.
* **H2**, a volatile read after a call with no write since: a callee returning something
  outside r3/f1/v2.
* **H3** (`skip_msr`), an `mfmsr` result read by anything but the `mtmsrd` that is also
  removed (that would leave the destination register unwritten).

The tool reads `ppc/` generated with the options **off** (it reasons about the `ctx.X`
spelling, and warns if locals are already declared), builds a statement-level CFG per
function and runs a forward may-analysis over bitsets. `--self-test` runs eight
known-answer functions plus the image's positive control: all 100 r12-based ladders
must be flagged under `nonarg`.

**Census for step 1** (cr, ctr, xer, reserved, msr): H2 0; H3 0 of 257 mfmsr sites (the
pattern is always `mfmsr rA; mtmsrd r13,1; lwarx ... stwcx.; mtmsrd rA,1`); `xer.so` has
0 writers, so the compare's copy of it is 0 in both forms; **H1 35 sites in 8
functions, all unreachable**:

| function | what it is |
|---|---|
| `sub_821C75C8` | duplicate of `loc_821C75C8` inside `sub_821C7538` |
| `sub_827D5BF4` | duplicate of `loc_827D5BF4` inside the display-list interpreter `sub_827D5B18` |
| `sub_8280FDE8`, `sub_8280FDFC` | duplicates inside memcpy's `sub_8280FDD8`, entered mid-loop with ctr live |
| `sub_82810280`, `sub_8281028C` | duplicates inside memset's `sub_82810270`, same shape |
| ~~`sub_82810300`~~ | memset's last two tail stores. **Removed 2026-12-18:** memset is now widened over them (open item 0zm), so this address is no longer a function |
| `sub_82991EA0` | a setjmp-shaped context save (mfcr of all eight fields into a buffer) |

None is named by a direct call in the generated code (other than by another entry on
this list), by a 32-bit data word in the image, or by a lis/addi pair in .text. The
data-word search fires on the interpreter and the Draw Thread root; the lis/addi search
fires on the audio thread root. The duplicates come from the bound overrides (the
coverage oracle's loop-header entries, gotcha 28): the code still runs, as a label,
inside its real function. They are listed in `config/local_register_accepted.txt`, and
each has a tripwire in `runtime/cpu/local_register_tripwires.cpp` that reports loudly
if it is ever entered. The tool fails if an accepted function has no tripwire.

## What the runtime had to change

* The moved fields leave `PPCContext` (ppc_context.h guards them on `PPC_CONFIG_*`), so
  anything of ours that touched `ctx.ctr` stopped compiling. Three debug helpers staged a
  target in `ctx.ctr` before `PPC_CALL_INDIRECT_FUNC` and now call it directly. The crash
  reporter's ctr print and null-indirect-call diagnosis compile only where ctr is still
  in the context, and otherwise print `ctr=(local, not visible)`. A thread-local record
  of every indirect target would keep that diagnosis, at a store per indirect call; not
  done.
* `MintedExportStub` recovered its ordinal from `ctx.ctr`. Each of 64 mint slots now has
  its own stub (return value unchanged, the log line was what would have been wrong).

## Measured (step 1)

M4 Pro, macOS 27, windowed, `config/part80_crowd_route.seq` with a 60 s soak, 1920x1080,
VSync / MSAA / MetalFX off, ZOMBIE and WORLD DETAIL 2.0 (via `CZ_SETTINGS_FILE`, the
player's file untouched), three runs an arm alternated, every `[fps]` window at >= 8,000
draws (65-66 an arm), each column fitted against draws and read at 10,000. Runner and
reader: `~/DR2CZ-troubleshooting/locals-ab/{run.sh,campaign.sh,an.py}`.

| column | base | locals | change |
|---|---|---|---|
| guest Main Thread | 6.77 ±0.05 | 5.89 ±0.02 | **−0.89 ms (−13%)** |
| guest Draw Thread | 5.25 ±0.06 | 4.16 ±0.02 | **−1.09 ms (−21%)** |
| renderer thread (`pump cpu`) | 7.09 | 7.18 | null |
| wall, mean | 7.98 | 8.11 | null |

Per run, guest Main: base 6.48 / 6.72 / 7.02, locals 5.80 / 5.92 / 5.96, no overlap.
The wall does not move at these settings because the frame is bound by our renderer
thread and the GPU, not by the guest: the saving is headroom, and it converts to frame
rate where the guest is the bound (part 118's Linux shape, slower CPUs, the Deck). Binary
60.7 -> 56.4 MB. No tripwire fired in six runs.

Picture: a title-screen boot of each build with `CZ_VK_FRAME_DUMP` / `CZ_VK_FRAME_STATS`.
Every frame whose draw fingerprint occurs in both runs has an identical pixel hash (0
mismatches); 80 of 154 dumps are byte-identical, the boot logos entirely, the rest the
animated title at different moments.

**Operator play test (2026-12-18):** a windowed session on the player's own settings, played well into the game and quit through the title's own menu: "Game is running fine", 0 tripwire lines, no guest fault, no stall.

**Not run on this machine** (no Xenia captures here): the A5 kernel-call gate, the two
PM4 oracles, `part47_gates.sh`'s picture correlation. **Not built**: Linux, Windows.

## Step 2: non_argument + non_volatile, and the local_sync list

These two cannot reach "zero hazards", because the hazards are real code. The census
over an options-off ppc/ (`tools/gen_ppc_options_off.sh`) found 176 functions reading a
moved register before writing it, 82 of them called:

* **`__finally` blocks.** The parent calls the block with `addi r12,r31,N; bl block`, and
  the block reads the parent's r30/r31 directly (`mr r3,r30`). They run on every normal
  exit, so locals would crash them.
* **Split-function halves and duplicate entries**, entered with the other half's
  registers live.
* **Helpers the compiler trusted**: callers keep f0, r12 or v57-v63 live across calls to
  leaf helpers that leave them alone (and `__chkstk` takes its size in r12).

So our XenonRecomp patch (`patches/XenonRecomp/0015`) adds `local_sync_file_path`: for a
listed function, the caller stores its locals for the function's `regs` into
`ctx.spill_*` before the call and reloads `out` after it. The function starts those
locals from `ctx.spill_*` and, when it has `out`, runs its body in a lambda so every
return reaches the write-back. All other functions keep plain locals.

The list is **solved, never hand-written**: `find_local_register_hazards.py
--emit-sync` iterates to a fixpoint (an entry-read puts a unit in `regs`; a volatile read
after a call puts it in the callee's `out`; an `out` unit must not be stale at an exit;
a call to a listed function reads its `regs`). The default run is the gate: it fails if
`config/local_sync.toml` differs from a fresh solve, or if a value comes from an
indirect call. The first solve listed 1,078 functions. Each extra one traced back to a
classifier error, fixed with a known-answer test:
* a vector stack save by `stvlx128` (a byte loop) counted as a use of v64/v65, and spread
  to 776 callers of one vector helper;
* `ctx.v63 = vTemp` and a complete set of element writes from one `vslw128` counted as
  partial writes;
* `subfe rD,rA,rA` counted as a use of rA, although its value cannot matter.

The final list is 219 functions, 17 of them with `out`.

Two classes cannot be synced, because nothing calls them directly:
* **29 functions referenced only from exception scope tables.** Only an SEH dispatch would
  call them, and the kernel layer here has none (`RtlUnwind` is a stub).
* **18 address-taken functions.** Each needs only v125, v26 or r17 on a path the analysis
  cannot rule out (`vspltw128 v13,v125,0` in `sub_82679858`, `stvx128 v26` in a loop in
  `sub_8291B158`). On such a path the original reads a caller's garbage, which locals do
  not make worse.

The mouse camera read the CALLER's r31 at a hook. It now records the camera update's
fourth argument (`mr r31,r6` in its prologue), which agrees with the old capture on
32,768 of 32,768 queries. Part 93's "the entry never fires" is retracted in place in
`native_kbm.cpp`.

### Measured (step 2 against step 1)

Same harness, three runs an arm alternated, read at 10,000 draws:

| column | step 1 | step 2 | change |
|---|---|---|---|
| guest Main Thread | 6.56 ±0.06 | 4.96 ±0.05 | **−1.60 ms (−24%)** |
| guest Draw Thread | 4.60 ±0.05 | 3.03 ±0.02 | **−1.57 ms (−34%)** |
| renderer thread | 7.65 | 7.48 | inside noise |
| wall, mean | 8.60 | 8.34 | inside noise (−0.07 at 9,500) |

Per run, guest Main: step 1 6.43 / 6.74 / 6.69, step 2 4.74 / 5.05 / 4.96. One step-1 run
reached the crowd for only 2 windows; the fit carries it. Step 1 read 5.89 in its own
campaign that morning and 6.56 here, so compare arms run together, never numbers taken
on different days (gotcha 50/51).

**Both steps against the original, guest Main 6.77 -> ~4.96 (−27%), Draw 5.25 -> ~3.03
(−42%)**, chained through step 1's two campaigns, not measured in one. Binary 60.7 -> 51.9 MB.

Picture: a title-screen boot against the original build, 0 pixel mismatches over the
2,333 frames whose draw list occurs in both. Not run here: the Xenia-capture gates. Not
built: Linux, Windows. Owed: an operator play session.

## Step 3: `skip_lr`, with a targeted caller-identity channel

`skip_lr` removes the LR writes from every `bl`/`bctrl` and suppresses `mflr`/`mtlr`:
guest functions return through the C++ `return`, not through LR. Turning it on exposed
two separate dependencies in the runtime: behavioural hooks that identify their call site
from `ctx.lr` on entry, and diagnostics that print caller addresses (or walk saved-LR
slots) for humans.

### Audit of the runtime's `ctx.lr` reads (2026-12-21)

The HEAD tree had 93 syntactic references across 22 runtime files (`ctx.lr`, `ctx->lr`,
`g_ppcContext->lr`, `.lr` in diagnostic map keys and `crash_report`'s pointer). Classified
one by one:

**Behavioural (8 targets, 10 call sites; every one reads LR on entry):**

| target | hook / gate | call site (return address) | verification |
|---|---|---|---|
| `sub_8277F0B8` | `zombie_heap.cpp`: grow the title's Zombie heap block only for `sub_825B7548` | direct `bl` at `0x825B76B8` → `0x825B76BC` | live boot log |
| `sub_8277DD40` | `zombie_heap.cpp`: grow the heap only for `sub_825B7548` | direct `bl` at `0x825B76D0` → `0x825B76D4` | live boot log |
| `sub_8246BF48` | `camera_fov.cpp`: game-side FOV substitution only at the roaming camera getter | `bctrl` at `0x8246E318` → `0x8246E31C` | live `fov=10` log (`43 -> 53 deg`) |
| `sub_82805510` | `native_kbm.cpp`: record the camera object only for the camera update's queries | direct `bl` at `0x8246FA68`/`0x8246FA80` → `0x8246FA6C`/`0x8246FA84` | live `CZ_KBM_CAM_TRACE` log |
| `sub_82553130` | `coop_outfit_default.cpp`: session predicate is level-start only at `sub_8249D924` | direct `bl` at `0x8249D924` → `0x8249D928` | static generated-call-site check (no local two-instance harness) |
| `sub_8247B020` | `coop_items.cpp`: bring-item `GetUserPlayer` substitution | direct `bl` at `0x823E744C` → `0x823E7450` | `CZ_CALLER_LR_SELFTEST` real-hook check |
| `0x829C2734` (`__imp__XamGetSystemVersion`) | `imports.cpp`: return the co-op session version only to the two session wrappers | direct `bl` at `0x825F209C`/`0x825F2218` → `0x825F20A0`/`0x825F221C` | `CZ_CALLER_LR_SELFTEST` |
| `sub_8255B910` | `online_log.cpp`: arm the joiner-ready default-outfit dress | direct `bl` at `0x8257CE74` → `0x8257CE78` | `CZ_CALLER_LR_SELFTEST` (arms `g_hostDressArmedByReady`) |

The rest were diagnostics or dead code: `coop_call.cpp`, `coop_host.cpp`,
`coop_friends.cpp`, `coop_outfit.cpp` (trace gates and print lines), the remaining
`coop_items.cpp` logs/chain/key fields, `pc_options.cpp`, `prop_attach_guard.cpp`,
`rumble_guest.cpp`, `zombie_parts_trace.cpp`, `d3d_hooks.cpp` (`CZ_BINMASK_PROBE`),
`guest_probe.cpp`, `debug_tunables.cpp` (the live capture log plus an `if (false)` branch),
`local_register_tripwires.cpp`, `guest_thread.cpp` (`CZ_WAIT_CALLERS`), `crash_report.cpp`
(and its saved-LR back-chain walk), `imports.cpp`'s `g_ppcContext->lr` logs and
`KeBugCheck` backtrace, and `d3d_draw.cpp`'s reserve log. They now go through
`runtime/cpu/caller_lr.h`: under `PPC_CONFIG_SKIP_LR` they print `n/a` and any value-only
use is 0, so none can print a stale tracked address as truth. Guest saved-LR stack walks
also stop honestly (`FormatGuestChain`, `FormatGuestBacktrace`, `WaitCallerRecord`,
`KeBugCheck`), because `mflr`/`mtlr` suppression leaves those stack slots unwritten.

**The three non-r12 `mflr`s** out of 26,266 (the other 26,263 are the standard
`mflr r12` / `mtlr r12` save/restore): `sub_8281B350` (`mflr r31` around a call to
`__imp__RtlUnwind`, then `mtlr r31`), `sub_82991B80` (`mflr r0` saved at `8(r1)` and
restored on the RtlUnwind path), and `sub_82991EA0` (a setjmp-shaped context save, already
on `config/local_register_accepted.txt` with a tripwire). The first two are safe:
`RtlUnwind` is the honest-failure stub in `import_stubs.cpp` that returns normally, and
the function then returns through C++; the saved LR is not consumed as a value. The
third is unreachable and remains tripwired. No other guest code reads LR as data.

### XenonRecomp patch 0018: targeted caller identity

`patches/XenonRecomp/0018-skip_lr-keep-caller-identity-for-a-configured-set-of-hoo.patch`
adds `caller_lr_file_path` (here `config/caller_lr.toml`, the eight behavioural targets
listed above). With `skip_lr = true` and a caller-LR list, the recompiler:

* emits `ctx.lr = call+4` before a direct `bl` whose target is in the tracked set;
* emits it before every `bctrl` (target known only at runtime; this is what preserves
  the virtual FOV getter);
* closes the tracked set over tail branches (`b`, conditional branches, `bdnz`, and the
  patch-0016 fall-through into the next function) and seeds it with every function that
  executes an indirect tail call (`bctr`/`bnectr`), so a tracked function reached by a
  tail call still sees its caller and an untracked direct call cannot observe a stale
  tracked value;
* leaves `mflr`/`mtlr` suppressed and does not write `ctx.lr` on untracked direct calls.

`ppc_context.h` keeps `uint64_t lr` when `PPC_CONFIG_CALLER_LR` is defined (skip_lr plus
a caller-LR list) so hook code compiles against it; without the list the patch is
inert/upstream-identical. Host-initiated guest calls (`coop::GuestCall`, pc-options
`GuestCall`, `CallGuestAt`, APC/timer/audio callbacks, new-thread entry) clear `ctx.lr`
under skip_lr (`CZ_RESET_CALLER_LR`) because they have no guest return address.

Census after regeneration (from the recompiler log and `tools/verify_caller_lr.py`):
8 configured targets, 745 indirect-tail seeds, 781 tracked functions after tail closure
(28 tail-branch ancestors); **3,783 direct `bl` sites keep `ctx.lr`, 30,248 `bctrl` sites
keep it, 111,548 direct `bl` sites drop it** — 34,031 LR stores remain of the previous
159,394 (78.6% static sites removed).

### Verification (Windows x64, this fork session)

* `XenonRecomp` rebuilt patched; `ppc/` regenerated with a clean log (0 `ERROR:`,
  0 `jump outside function`); `config/local_sync.toml` still solved at 219 entries by
  `tools/find_local_register_hazards.py` on an options-off `ppc/` (CLEAN: 0).
* `tools/find_unlowered_switches.py`: 0 unlowered dispatches, 0 defects (2 benign
  frameless thunks); `find_dropped_branches.py`: no dropped branches.
* `tools/verify_caller_lr.py`: gate OK over all 227 generated TUs and all ten behavioural
  return addresses.
* `cz_runtime --smoke`: OK, 58,287 mapping entries; headless DebugJump boot clean (no
  fault, no tripwire); current player settings via an untouched copy with
  `CZ_SETTINGS_FILE`.
* Live behaviour: `[zombieheap]` SW Texture heap and Zombie heap growth lines fire
  (both `sub_8277F0B8`/`sub_8277DD40` caller gates); `[fovparam] lr=8246E31C` and, with
  `fov=10`, `[fovgame] game-side fov ACTIVE ... base+10 deg ... -> 53.00 deg`;
  `[camlook] captured camera object ... (from lr=8246FA6C)`.
* `CZ_CALLER_LR_SELFTEST=1 CZ_XLIVE_COOP=1 CZ_COOP_ITEM_SYNC=0`: OK — exercises the real
  `XamGetSystemVersion`, `sub_8255B910` + joiner-ready flag, `sub_8247B020` bring-item
  substitution, and the host `GuestCall` stale-LR clear. `coop_outfit_default`'s
  `sub_82553130` gate is verified at its generated call site; no local two-instance
  co-op harness was available.
* Picture parity (headless title boot with `CZ_VK_FRAME_STATS`, settings copy with
  `skip_intro_logos=0`, 1920x1080): 18 draw-list+camera-fingerprint-matched frames had
  **0 pixelHash mismatches** for base vs new, new async vs sync
  (`CZ_VK_NO_TEX_WORKERS=1`, `[texasync] ON/OFF` confirmed), and base async vs sync.
  The shorter DebugJump run's larger animated menu/gameplay draw sets were not used for
  the pixel claim because the same draw fingerprint recurs at different animation phases
  (256 of 575 keys had >1 pixelHash within one run).
* Not run here: macOS/Linux builds, Xenia-capture gates (no captures on this machine),
  co-op two-instance play test. Owed: those and an idle-machine macOS windowed campaign.

### Measured (step 3 against base, Windows x64)

Both arms were built from the same current runtime source and recompiler options except
`skip_lr`/`caller_lr_file_path`; the baseline `ppc/` was regenerated with `skip_lr =
false` (the prebuilt binary in the tree was a stale `fix/windows-pin-few-pcores`
artifact and was discarded). Windows x64, clang-cl
Release, 8 physical cores / 12 logical CPUs, headless (`CZ_NO_WINDOW=1`), 1920x1080,
ZOMBIE/WORLD DETAIL 2.0, VSync/MSAA/FOV off, `CZ_FPS_CAP=500`, same settings file via
`CZ_SETTINGS_FILE`, `config/part80_crowd_route.seq` + 25 s soak, 145 s per run. Three
runs an arm alternated A1/B1/A2/B2/A3/B3; each run had 11-12 `[fps]` windows at >= 8,000
draws (`draws med` 8,560..11,089). Values are the per-run linear fit against draws read at
10,000 draws (mean +- half-range of the three runs; per-run values in brackets). The
machine was **not** a clean idle bench: it is a Windows desktop with the user's background
applications, and the A-arm spread is large (guest Main 7.08..10.15 ms).

| column | base (`skip_lr=false`) | `skip_lr=true` | change |
|---|---|---|---|
| binary size | 31,432,704 B | 29,929,472 B | **-1.50 MB (-4.8%)** |
| guest Main Thread | 8.91 ? 1.54 [7.08, 10.15, 9.51] | 8.71 ? 0.19 [8.47, 8.83, 8.84] | ?0.20 ms mean, inside the base spread; B below A2/A3 by ~0.9-1.1 ms, above the A1 outlier |
| guest Draw Thread | 5.82 ? 0.83 [4.94, 6.61, 5.91] | 6.05 ? 0.36 [5.61, 6.33, 6.21] | +0.23 ms mean; not the expected drop |
| `cz-draw` (`pump cpu`) | 17.94 ? 2.35 [15.42, 20.12, 18.27] | 18.48 ? 1.02 [17.19, 19.23, 19.02] | +0.54 ms mean, inside the base spread |
| Draw Thread fence wait (`guestwait` draw fence) | 15.22 ? 1.46 [13.73, 16.65, 15.26] | 16.05 ? 0.46 [15.48, 16.26, 16.41] | +0.83 ms mean |
| frame time, median | 19.60 ? 2.15 [17.44, 21.74, 19.61] | 20.30 ? 0.48 [19.67, 20.61, 20.63] | +0.70 ms; wall null/not a win |
| frame time, p99 | 34.31 ? 2.99 [31.35, 37.34, 34.25] | 37.12 ? 0.38 [37.26, 37.43, 36.67] | +2.81 ms |

Prediction: removing 78.6% of static LR stores should cut guest Main/Draw CPU, while the
wall remains bound by `cz-draw`/pump and the GPU (so wall should be a null). What this
campaign establishes: the binary shrinks by 1.50 MB and the guest columns do not regress
beyond the loaded-desktop spread; `cz-draw` remains ~18 ms and the wall/fence columns move
with it, not with the LR stores. What it does **not** establish: a clean-machine size for
the guest saving, because the user's desktop was not idle and one baseline run (A1) was a
fast outlier (43% spread in guest Main within the base arm). The expected guest saving is
still owed a clean idle-machine A/B/A (macOS M4 Pro per this file's step 1/2 runbook, or
Windows/Linux with background load controlled). The wall and p99 are explicitly **not**
a claimed improvement here.
