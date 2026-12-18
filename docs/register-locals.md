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
| `skip_lr` | stops writing LR on every call | off: 63 reads of `ctx.lr` in our hooks identify callers by it |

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

## Still off

`skip_lr`: 63 reads of `ctx.lr` in our hooks identify callers by it. Each would need to
move to an argument or a mid-asm hook first; it is the last option.
