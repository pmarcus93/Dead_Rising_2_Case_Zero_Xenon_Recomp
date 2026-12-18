# Performance plan: three cuts on `cz-draw` (macOS, 2026-12-18)

Written to be executed in a fresh session. It needs nothing from the conversation that
produced it: the measurements are in `docs/macos-build-setup.md` ("MEASURED (2026-12-18
...)"), the raw data in `~/DR2CZ-troubleshooting/remeasure-1218/`.

## 0. Why these three, and why not the key move

At master `a5df13f` (register locals merged), on the crowd route at 10,000 draws, the
frame is 7.9-8.0 ms and is a serial chain: the guest Draw Thread waits on a fence that
`cz-draw` writes after recording, `cz-draw` waits on `cz-pump`, `cz-pump` waits on the ring
the Draw Thread fills. No thread is saturated, but `cz-draw` work converts about 1:1 to
frame time (`CZ_VK_NO_TEXMEMO=1`: `cz-draw` +0.39 ms, wall +0.34 ms).

A line-level profile of `cz-draw` (xctrace Time Profiler, 15 s at the crowd, 6,913 running
samples, `tp_p1.*` in the folder above) priced the candidates as shares of its running
time (~7.1 ms CPU a frame):

| item | share | ~ms | movable? |
|---|---|---|---|
| `Consume`, the register-log replay | 12.7% | 0.9 | of which the per-record `g_tail` release store is 2.6% |
| `vkResetCommandBuffer` in `BeginFrame` (MoltenVK freeing ~10k commands) | 4.5% | 0.32 | yes, off the thread |
| `R->snapshots` `unordered_map::find`, once or twice per texture fetch | 4.4% | 0.31 | yes, a filter in front |
| `DecodeTextureFetch` | 2.7% | 0.19 | the key-move half |
| pipeline map lookup + key compare + `GetPipeline` | 2.6% | 0.18 | lookup stays on D |
| stream `FlatCache` find + insert | 2.7% | 0.19 | lookup stays on D |

`perf-plan-part122.md` §7 item 1 (compute lookup keys on `cz-pump`) can only move the parts
that are pure functions of the registers: ~4-5%, ~0.3 ms, under its own 0.4 ms kill, and it
grows the draw record that `Consume` already spends 12.7% replaying. **Parked, not built.**
The three items below are ~0.8 ms together, each independent and each with a control arm.

## 1. Method (same for every item)

- **Build:** `cmake --build runtime/build -j12`. `ppc/` is current; do not regenerate.
- **Route and settings:** `~/DR2CZ-troubleshooting/remeasure-1218/run.sh <tag> <binary>
  [ENV=VAL ...]`: windowed (always; never `CZ_NO_WINDOW=1`), the recorded crowd route
  `config/part80_crowd_route.seq` plus a 60 s soak, 1920x1080, MSAA / VSync / MetalFX off,
  ZOMBIE and WORLD DETAIL 2.0 through `CZ_SETTINGS_FILE` (the player's file is untouched),
  `CZ_FPS_CAP=500`. Add `MTL_HUD_ENABLED=1` to watch it. Do not touch the keyboard or mouse
  during a run (the mouse camera is captured; Cmd-Tab escapes).
- **Arms:** every item lands with an env control arm, so A/B is one binary. Run **three
  runs an arm, alternated** (`base1 new1 base2 new2 base3 new3`), ~3.5 min a run, ~21 min a
  campaign. A loop like `locals-ab/campaign.sh` with the env arm instead of a second binary.
- **Read:** `python3 ~/DR2CZ-troubleshooting/locals-ab/an.py 10000 base='log_base*.txt'
  new='log_new*.txt'`. It fits each `[fps]` column against draws over windows >= 8,000 and
  reads it at 10,000. **Quote `pump` (that is `cz-draw`'s CPU) first, then `wall_mean`.**
  The wall median sits on a 1 ms grid and cannot read sub-ms changes (gotcha 572).
- **Confirm it engaged:** each item has a counter (below); a null with a silent counter
  proves nothing (gotcha 151). Re-profile with `remeasure-1218/profile.sh <tag>` if a
  result is surprising; the parse and symbolize steps are in §5.
- **Picture:** a title-screen boot of each arm with `CZ_VK_FRAME_DUMP` +
  `CZ_VK_FRAME_STATS`, compared on frames whose draw fingerprint occurs in both (0 pixel
  mismatches expected: none of these items can change a pixel, so any mismatch is a bug).
- **Validation:** one short run with `CZ_VK_VALIDATION=1` for item 1 (it touches command
  pools and threads).
- **Commits:** one per item, prediction stated in the message, no Claude trailer. Each
  result recorded in `docs/macos-build-setup.md` as SHIPPED or NULL.

## 2. Item 1: reset the frame's command buffer off `cz-draw` (~0.32 ms)

**What happens now.** At the swap, `cz-draw` waits for the oldest slot's fence
(`vk_renderer.cpp` ~16685, `oldest = (frameSlot + 1) % framesInFlight`), advances
`frameSlot` to it, and `BeginFrame` (~15030) immediately calls `vkResetCommandBuffer` on
that slot's buffer. MoltenVK's reset walks the ~10k recorded commands and returns each to
its type pool (`MVKCommandBuffer::reset` -> `MVKCmd*::getTypePool`), on the critical thread.

**Change.** Reset each slot as soon as its GPU work completes, on a helper thread, so the
buffer is already clean when `BeginFrame` reaches it.

1. **One command pool per frame slot.** Today all slots allocate from `R->cmdPool`
   (created ~9270; also used by immediate submits ~10331, MetalFX `mfxCmd` ~8131 and
   ~30107). Vulkan requires external synchronization on the POOL for
   `vkResetCommandBuffer`, and MoltenVK's command type pools live on the pool, so a reset
   on another thread while `cz-draw` records from the same pool is a real race. Create
   `R->framePool[kMaxFramesInFlight]` (same flags) and allocate `frames[i].cmd` from
   `framePool[i]`; everything else stays on `R->cmdPool`. Nothing else may allocate from a
   frame pool.
2. **A `cz-cbreset` thread.** After the frame's `vkQueueSubmit` (find it next to where
   `fs.inFlight = true` is set for the frame), post the slot index to the thread (a small
   mutex + condition variable queue is fine: three posts a frame at most). The thread
   `vkWaitForFences` on that slot's fence (waiting on a fence from two threads is legal;
   it must NOT reset the fence, the swap path owns that), then `vkResetCommandBuffer`, then
   sets `std::atomic<uint32_t> g_cbResetDone[slot] = submitSerial`.
3. **`BeginFrame`:** if `g_cbResetDone[slot]` matches the serial of the slot's last submit,
   skip the reset; otherwise reset inline as today (the fallback, counted). The slot's own
   fence wait at the swap stays exactly where it is.
4. **Control arm:** `CZ_VK_NO_ASYNC_CB_RESET=1` keeps today's inline reset (and still uses
   the per-slot pools, so the arm isolates the thread, not the pool split; if a doubt
   arises, a second arm `CZ_VK_SHARED_FRAME_POOL=1` restores the single pool).
5. **Counters:** `COUNT` lines for "frame command buffer: reset ahead on cz-cbreset" and
   "... reset inline (helper had not finished)". Expect inline ~0 at the crowd with three
   frames in flight (the GPU finishes a slot ~2 frames before it is reused).
6. **Platforms:** the code is generic Vulkan. Keep it on everywhere unless a non-Apple
   platform measures a loss (the reset cost is a MoltenVK property; other drivers reset a
   one-time-submit buffer cheaply, so elsewhere expect a null, not a loss).

**Watch for:** `CZ_VK_FRAMES_IN_FLIGHT=1` (submit and wait immediately: the helper must
not deadlock; the inline fallback covers it), the MetalFX split frame (`mfxCmd` stays on
`R->cmdPool` and is untouched), device teardown (join the thread before destroying pools),
and a swapchain or resolution rebuild that waits idle (the helper must not hold a reset
across it; `vkDeviceWaitIdle` + draining the queue is enough).

**Prediction:** `cz-draw` −0.25 to −0.35 ms at 10,000 draws, wall −0.2 to −0.3 ms, the
`BeginFrame` share in a re-profile ~0. **Kill:** `cz-draw` gains under 0.15 ms on the fit.

## 3. Item 2: a filter in front of the resolve-snapshot lookup (~0.3 ms)

**What happens now.** `UploadTextureUncached` (~11649) builds `snapKey` and calls
`R->snapshots.find` for every non-cube texture fetch, and a second `find` with the other
depth bit when the first misses. The crowd run shows `texture: cache hit` 79.1M against
~5.5M fetches served by a snapshot, so **most fetches pay two hash lookups to learn that
the address is not a resolve destination.** The map (`std::unordered_map<uint32_t,
Snapshot>`, ~6030) is changed in exactly two places, both in the resolve path: `emplace`
(~29090) and `erase` (~29006).

**Change.** Keep the map, put an exact-enough filter in front of it.

1. `std::vector<uint16_t> g_snapPageRefs` indexed by `(address & 0x1FFFFFFF) >> 12`
   (128K entries, 256 KB), counting snapshots whose base address falls in each 4 KB page,
   both depth bits together. Increment at the `emplace`, decrement at the `erase`. If any
   other path clears or rebuilds `R->snapshots` (search for `snapshots.clear`, a
   resolution change, device teardown), reset the array there too.
2. At ~11649: if `g_snapPageRefs[page] == 0`, skip both finds and take the `snap ==
   end()` path directly. Leave the cube path (~11080, ~11112, ~11581, ~11612) alone; it is
   rare and keyed by face stride.
3. **Control arm:** `CZ_VK_NO_SNAP_FILTER=1` always does the finds.
4. **Positive control (gotcha 30):** under `CZ_VK_SNAP_FILTER_CHECK=1`, do the finds
   anyway when the filter says "none" and `COUNT` any hit ("snapshot filter said none but
   the map has one"). Must read 0 on a full crowd run; break the decrement on purpose once
   (skip it) and confirm the check fires.
5. **Counters:** "texture: snapshot lookup skipped by the page filter" and "... filter
   passed, map consulted".

**Prediction:** skipped on ~90% of fetches; `cz-draw` −0.2 to −0.3 ms; picture identical.
**Kill:** under 0.1 ms, or any non-zero count from the check.

## 4. Item 3: publish `cz-draw`'s replay progress less often (~0.18 ms)

**What happens now.** `Consume` (`pump_split.cpp` ~236-333) does `g_tail.store(t,
release)` after EVERY non-run record (~329), so after every draw. `g_tail` is read by W in
three places: queue space (`Reserve` ~174 and the run-merge path ~448; `wSpaceWaits` is ~0
at any load) and the run-ahead table (`PendingStoreValue` ~629, `NoteWaitUnmet` ~656). The
line bounces between the two cores on every draw.

**Correctness constraint.** `PendingStoreValue` reads "has D landed this store?" from
`g_tail`. If `g_tail` lagged behind a landed store and the GUEST then wrote that word
again, W would answer with the stale pending value. So **a store must be published
immediately after it lands**, exactly as today. Draws carry no such obligation: nothing W
does depends on whether D has finished a draw.

**Change.** In `Consume`, publish `g_tail` after `kStore`, `kIrq` (already explicit at
~275), `kSwap`, and any record kind that is not a draw; for draw records publish only when
`t - lastPublished >= kPublishDwords` (start at 4,096 dwords, 1/N of the log, so W's space
check never waits on it) or when the stream runs dry (the end-of-`Consume` store ~331
already does that). Read `pump_split.cpp`'s record kinds before choosing the set; when in
doubt, publish.

- **Control arm:** `CZ_SPLIT_PUBLISH_EVERY=1` restores per-record publishing.
- **Counters:** `wSpaceWaits` must stay ~0; `waitsByPending` and `waitsOnOurStore` must be
  unchanged within noise (they are in the split's stats block). A change in either means
  the publish set is wrong.
- **Gates:** both PM4 oracles and the A5 kernel-call diff (`CLAUDE.md` Commands), because
  this touches the split's ordering contract.

**Prediction:** `cz-draw` −0.1 to −0.2 ms. **Kill:** under 0.08 ms, or any counter change.

## 5. Re-profiling recipe (if needed)

`remeasure-1218/profile.sh <tag>` runs the route and records 15 s of Time Profiler at the
crowd (`tp_<tag>.trace`, the binary's load address in `load_<tag>.txt`). Then:

```
xctrace export --input tp_<tag>.trace \
  --xpath '/trace-toc/run[@number="1"]/data/table[@schema="time-profile"]' > tp.xml
python3 tp_parse.py tp.xml tp.samples          # tid, innermost cz_runtime frame
dsymutil runtime/build/cz_runtime_ab -o cz_ab.dSYM
# cz-draw's tid = the one whose stacks contain DrawThread
awk '$1==TID && $2!="-"{print $2}' tp.samples | sort | uniq -c | sort -nr > addrs.txt
awk '{print $2}' addrs.txt | xargs atos -i -o cz_ab.dSYM/Contents/Resources/DWARF/cz_runtime_ab \
  -l <load address> > atos.txt
python3 agg.py addrs.txt atos.txt              # by function, by line, inclusive
```

`tp_parse.py`, `agg.py` and `selftime.py` (self time per function from a macOS `sample`
file) are in `~/DR2CZ-troubleshooting/remeasure-1218/`. The innermost frame inside our binary is a return address when
the leaf is in MoltenVK, so its line can be the call or the line after; check the MoltenVK
frames above it.

## 6. Order and what comes after

1. Item 1, then item 2, then item 3: largest and most isolated first. Item 3 last because
   it touches the split's contract.
2. After all three, re-run the A/B/A baseline-vs-all and re-profile `cz-draw`. If the
   wall moved by ~0.5 ms or more, **re-offer the frames-in-flight question** (3 vs 2; the
   user prefers lower latency if the headroom allows; memory `fif3-may-revert`).
3. Candidates the profile left for later: `Consume`'s replay itself (12.7%, mostly the
   cross-core read of W's freshly written lines), `DecodeTextureFetch` (2.7%), the
   `DrawCapture` vector push (1.5%, a copy per draw), the pipeline map (2.6%).
4. Owed regardless: a Linux and a Windows build of master (register locals and the
   fall-through fix were built only on macOS), and item 1 on those platforms.
