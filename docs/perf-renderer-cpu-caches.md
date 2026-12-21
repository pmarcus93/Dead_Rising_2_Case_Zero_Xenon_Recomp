# All-platform renderer CPU cuts: flat caches, pipeline table, memo, capture and async texture decode

This is a cross-platform change (macOS, Linux, Windows), aiming at the renderer thread
`cz-draw` — the frame's bound on every platform in the 2026-12 measurements (macOS M4 Pro
at 1920x1080: wall 7.9-8.0 ms, `cz-draw` 7.1 ms; Linux at the detail-2.0 crowd: `cz-draw`
bound ~10 ms). The work came out of comparing the Unleashed Recomp renderer's performance
techniques against this port: its headline wins (async PSO precompilation, pipeline cache,
bindless resources, renderer-thread decoupling) are already present here; the remaining
safe, portable transfers are reducing per-draw/per-fetch CPU locality and container cost,
and moving first-sight texture decode off the frame thread.

## Changes in `runtime/gpu/vk_renderer.cpp`

1. **`FlatCache` is a structure-of-slots (AoS), not three parallel arrays.**
   `gens[i]` / `keys[i]` / `vals[i]` were three cache lines per probe plus one for the
   value on a hit. One `Slot { key, gen, val }` puts the generation and key together so an
   empty probe reads one line and a hit reads the same line plus its value. The generation
   / tombstone state machine and the `FlatCache` API are unchanged.

2. **Pipeline table is a flat open-addressed table, not `std::unordered_map`.**
   `PipelineTable` stores the state byte first, the 56-byte padding-free `PipelineKey` in
   the same cache line, and the `VkPipeline` handle beside it. A probe no longer chases a
   `unordered_map` node pointer to read the key. No erases (pipelines live for the process),
   so there are no tombstones and `Grow` rehashes live slots only.

3. **`TexSlotMemo` is two-way, and a memo miss does one lookup.**
   `UploadTexture` had one fetch-constant memo entry per sampler slot; a material alternating
   two textures in one slot missed every time. Two entries per slot with a `last` index keep
   both and promote the most recently used. `UploadTextureUncached` now hands back the
   `TextureEntry*` on the normal cache-hit return, so the memo miss no longer re-hashes the
   key and calls `TexFind` a second time (only upload/snapshot/dummy answers need the
   fallback lookup). Controls: `CZ_VK_TEXMEMO_1WAY=1` and `CZ_VK_TEXMEMO_OLD_LOOKUP=1`.

4. **`DrawCapture` is filled in place in `R->capBuf`.**
   The pump built a local `DrawCapture` (~456 bytes) and `push_back(cap)` copied it on every
   drawn call. `emplace_back()` now reserves the slot and a scope guard pops it on the
   early returns; a user-provided empty default constructor prevents `emplace_back()` from
   value-initializing the whole POD. The pump writes each capture once.

5. **First-sight texture decode runs on the guard-pool workers and finalizes before submit.**
   A new texture used to cost ~60 µs of synchronous untile/mip/guard CPU on `cz-draw` before
   the draw could be recorded; a streaming burst carries hundreds in one frame (part 77:
   773 uploads, 57.3 ms decode of a 100 ms burst frame). The bindless slot is only an index
   into the descriptor array, so the image and descriptor do not have to exist when the
   draw is RECORDED — only before the frame's command buffer is SUBMITTED.
   - At first fetch, `UploadTextureUncached` snapshots the source bytes (`[va, va+srcBytes)`
     and the bounded mip-chain range from `mipAddress`) into the job, allocates and returns
     the slot immediately (recorded in `pendingSlots` so a same-frame second fetch reuses
     it), and queues `DecodeTextureCore` onto the guard pool's workers.
   - `DecodeTextureCore` runs the same base untile, mip chain, mip guards, source guard and
     `CreateImage` (image creation moved here in the follow-up) as before, writing its
     counters/timings into the job instead of the renderer's global ledgers. It reads only
     the job's snapshot, never guest memory. `CreateImage` now takes one mutex around its
     image pool and counters because it runs on workers too.
   - `FinalizePendingTextures` (called in `SubmitFrame` before `FlushTextureUploads`) waits
     for the jobs (helping drain the queue itself, so a starved pool cannot deadlock it),
     then runs the remaining cz-draw work in fetch order: golden store/quarantine, gravel,
     scan diagnostics, descriptor update, `TexInsert`. The staging memcpy is dispatched
     back to the guard workers as a parallel task into the slice reserved by
     `StagingReserve`; `FlushTextureUploads`/`FinalizePendingTextures` wait for those tasks
     before any copy command can read the staging buffer.
   - **Dedicated transfer queue where the device exposes one.** A non-graphics queue family
     with `VK_QUEUE_TRANSFER_BIT` and timeline semaphores is chosen at device creation on
     drivers that have one (many discrete Windows/Linux configurations). Guest texture
     images and the staging buffer use concurrent queue sharing; copies are recorded into
     a copy-family command pool and submitted on `R->copyQueue` with a timeline signal;
     `SubmitFrame` waits on that timeline value at TOP_OF_PIPE in the graphics submit. On
     MoltenVK's single family this stays OFF and copies remain on the frame queue.
     Controls: `CZ_VK_NO_COPY_QUEUE=1` (transfer queue) and `CZ_VK_NO_TEX_WORKERS=1`
     (synchronous decode path).
   - Copy-command recording and finalization (descriptor updates, `TexInsert`, golden
     store) remain on `cz-draw` at the batch flush, where the shared cache and submission
     ordering live; the remaining burst cost there is the small record/bookkeeping part.

## Verification so far

- Builds cleanly against the current tree; `./runtime/build/cz_runtime --smoke` passes.
- 25 s headless boot with all changes: exits via timeout (expected), frames progress, no
  assertions or tripwires; `[texmemo] ... 0 disagreements`.
- Two-way memo hit rate, same binary, 18 s headless boot each arm:
  `CZ_VK_TEXMEMO_1WAY=1` **8,677,541 hits / 7,364,304 misses (54.1% served)** vs two-way
  **8,893,680 / 6,773,228 (56.8%)**, both with 0 disagreements (~8% fewer misses).
- Async texture decode, 20 s headless boot: `[texasync] ON`, **910 async decodes queued**,
  **1,632 pending slot reuses**, 0 decode/image failures, 913 uploads (sync control 915,
  within run-to-run frame-count variance), same decode split (aggregate worker time) and
  same batch flush statistics. An 18 s / 12 s headless boot gave 796 queued = 796 uploaded.
  `CZ_VK_NO_TEX_WORKERS=1` logs `[texasync] OFF` and follows the old path.
- Picture parity: autoroute (DebugJump to Case 0-2) async vs sync with `CZ_VK_FRAME_STATS`
  and `CZ_VK_FRAME_STATS_SURFACE=0684B000`: 18 content-matched frames (same draws,
  vertices, drawFingerprint, cameraFingerprint) had **18/18 identical pixelHash**; the
  surface address reported no scene content in this era, so the presented hash is the
  comparison. No mismatches. Re-run after moving `CreateImage`, staging memcpy and the
  transfer queue: **17/17 matched frames identical**.
- Transfer queue on MoltenVK: `[texcopy] dedicated transfer queue OFF (no non-graphics
  transfer family)`; Mac always exercises the same-queue fallback. The copy-queue branch
  is compiled on every platform but not runtime-tested here; `CZ_VK_NO_COPY_QUEUE=1` is
  the control, and Windows/Linux validation is owed on a driver with a second family.
- Preliminary windowed crowd-route campaign (1920x1080, VSync/MSAA/MetalFX off, details
  2.0, `CZ_NO_AUDIO_OUT=1`, 3 runs/arm attempted): the host was loaded and two runs were
  invalid (`base1` never held the crowd, `new3` ran at 12-18 ms wall across all loads).
  On the cleanest adjacent pair (`base2` vs `new1`, fitted at 10,000 draws): `cz-draw`
  **6.92 ±0.06 -> 6.45 ±0.04 ms (-0.47 ms, -6.8%)**, wall 8.34 -> 8.34 ms (null),
  guest Main 4.88 -> 4.42, guest Draw 2.87 -> 2.61. Second pair (`base3` vs `new2`, both
  noisy): direction same on `cz-draw` (7.17 -> 6.91 ms). **A clean 3v3 on an idle machine
  is still owed**; that campaign only covered changes 1-2, not changes 3-4.

## Not taken: unfolding the lazy resolve copy

Unleashed's copy-bypass optimization defers a surface copy until its texture is actually
used, which requires the render target to remain intact until then. This port's PM4/Xenos
path shares one EDRAM image for every render target, so a resolve's source is overwritten
by the next pass before any future consumer is known. Deferring that copy would have to
predict that no later draw samples it — a stale-texture failure with no inline recovery.
The existing `CZ_VK_COPY_CENSUS` measured 36.4% dead copies (0.10-0.28 ms GPU on the old
3070/Linux baseline), but it stays a named-and-not-built item until a per-target surface
architecture exists.
