# Drawing the tiled scene once (`CZ_PM4_TILE_ONCE`)

**State (2026-12-21): ON by default on every platform, the user's call; `CZ_PM4_TILE_ONCE=0`
is the control.** Measured on Windows and macOS. Not yet built or measured on Linux, and not
yet played through by a person.

## The idiom

The Xbox 360's EDRAM is 10 MB. A 1280x720 colour + depth target at 2x MSAA does not fit,
so D3D's *predicated tiling* records the scene once into indirect buffers and has the ring
run the same list of buffers once per tile, under a different bin select each time:

    SELECT 80000003, buffer list      columns 0..640
    SELECT 0000000C, the SAME list    columns 640..1280
    SELECT FFFFFFFF                   the rest of the frame

Packets that belong to one tile (its window offset and scissor, its resolves) are
predicated on that tile's bins. During the first run the GPU also measures each draw's
screen extent and writes it over the draw's bin mask, so the second run can skip draws that
do not touch its tile. This runtime answers every extent query with "everywhere", so our
second run skips nothing.

Our EDRAM stand-in is full size and holds both tiles at their true screen position. The
second run therefore repeated the packet walk, the recording and the vertex work of the
whole scene to fill pixels one wider scissor would have covered: **43.1% of the executed
draws at the crowd** (3,626 left, 3,626 right, 1,157 untiled a frame).

## What the second run does that the first does not

Measured on 14 whole frames (`CZ_PM4_STREAM_DUMP`, `tools/pm4_tile_replay_diff.py`), title
screen to crowd:

* the ring holds the two selects and the same buffers in the same order, nothing else;
* the second run stores nothing, raises no interrupt, and waits only on
  `COHER_STATUS_HOST`, which this executor completes at once;
* the only packet bodies that change between the runs are the patched `SET_BIN_MASK_LO`s;
* the only packets it alone executes are `SET_CONSTANT`s (window offset and scissor,
  `RB_COPY_DEST_BASE`) and its own resolves and depth clear;
* register file after run 1, plus those `SET_CONSTANT`s, equals the file after run 2 in
  14 of 14 frames.

## The change (`gpu/pm4.cpp`, `TileOnce`)

The first run executes with its scissor widened from `0..640` to `0..1280`. Resolves copy
the window scissor, so they widen with it. The second run is not walked at all: the
`SET_CONSTANT`s the first run skipped are applied in its place. Two things need more:

1. **The right tile's clear.** `BeginTiling` clears tile 0 with a rect and every later tile
   through the clear bits of the previous tile's last resolve. With no previous tile that
   clear is issued up front, with the values the last scene's resolve carried.
2. **EDRAM-space rects.** The `Clear(Z)` after the near-actor prepass is relative to the
   tile, not the screen (phase5-notes §6fa.1, the player's "seam" bug). It is drawn at both
   tile origins.

**It commits before it can know.** The first build looked ahead in the ring for the second
run and declined every scene: the driver kicks the first run buffer by buffer while it is
still recording, so at `SELECT 80000003` exactly one buffer is there. Holding the ring for
the rest would serialize the guest's recording with our drawing. So a scene is committed on
the title's own rule and checked as it goes; a mismatch is printed as `UNEXPECTED` and
turns the arm off for the rest of the run. One scene has been drawn wrong by then.

**What is checked.** The first version compared the second run's buffers and little else, so
a scene of another shape could have lost part of its right half with `unexpected 0` in the
log. A review found that; each assumption is now a rule (`TileOnce*` in `gpu/pm4.cpp`, pure
functions whose `static_assert`s hold the case each must reject):

| in the first run | accepted | otherwise |
|---|---|---|
| a scene draw's scissor | reaches past column 640, or ends short of it | ends at 640: the driver cut a scissor of the title's own |
| a tile rect's scissor | reaches past column 1280 | the copy at the second origin would be clipped |
| a draw only the second tile runs | its resolve, or its copy of a rect | geometry of the right tile alone |
| a constant only the second tile sets | window offset and scissor, `RB_COPY_DEST_BASE` | it would have changed how the right tile draws |

All 14 dumped frames pass: 21,377 scene draws at the plain tile scissor, 42 resolves, one
rect, 127 deferred `SET_CONSTANT`s of those four registers. Each rule was also seen to fire
in the running game, by a temporary build that handed its call one bad value.

A scene whose clear VALUES change is not a mismatch: only the values its control word uses are
compared, that one scene keeps the old ones on its right half, and the next uses the new
ones. Four changes in quick succession do turn the arm off.

## The picture check

Two runs of this title never reproduce a frame, so the arms alternate inside ONE run
(`CZ_PM4_TILE_ONCE=80`) while the pause menu holds the world still, and F9 dumps every
resolve surface of several frames. Same-arm pairs are the null.

The presented frame is the wrong thing to compare: the pause menu covers it, and it matched
before anything had been shown about the scene. The resolve surfaces are upstream of the menu.

| scene | surfaces | result |
|---|---|---|
| street, 1080p | 70 | 68 byte-identical, scene colour and raw float depth included |
| crowd edge, one near-actor rect a frame | 70 | 68 |
| zombie grabbing the player across the seam, one rect a frame | 76 | 74 |
| street, 4x MSAA, shadows off | 37 | 35 |

The two others are the same pair every time (UI, animated under the pause) and differ as
much between frames of one arm.

The check fails when it should (`CZ_PM4_TILE_ONCE_POISON`): a wrong right-tile clear moves
all 1,036,800 right-half depth values and none on the left; rects at one origin only move
23% of the scene's pixels. Leaving the right-tile clear out is invisible on the street,
because the shadow atlas's resolve has already cleared the whole stand-in that frame.

## Speed

i5-13420H + RTX 4050 Laptop on AC, `tools/part80_crowdroute.sh`'s route, 1080p, shadows
high, no cap, arms alternating every 240 frames in one run; 15 paired blocks at the crowd.
Prediction before the run: 10-12 ms.

| at the crowd | per tile | once | change |
|---|---|---|---|
| frame, mean | 16.60 ms | 12.78 ms | **-3.82** (every block, -1.88 to -4.63) |
| frame, median | 16.53 | 12.68 | -3.84 |
| frame, p99 | 20.85 | 16.18 | -4.67 |
| packet walk | 8.50 | 5.80 | -2.70 |
| GPU | 5.58 | 4.60 | -0.98 |
| draws | 8,090 | 4,614 | -43% |

The same laptop at 2560x1080, shadows medium, windowed, with the checks above in place
(`crowd_bench.py tile-once`, 19 pairs of 120 frames): median 18.01 -> 13.74 ms (-4.28, lower
in 19 of 19), p99 25.55 -> 19.72, walk 9.01 -> 5.86, GPU 5.78 -> 5.01, 0 unexpected in 5,826
scenes.

### macOS (M4 Pro, 2026-12-21): a small gain, provisional

`crowd_bench.py tile-once`, 1080p, one run each, **on battery** and with a load average of
4-11 at the start, so these say which way it goes and not how far:

| at the crowd | per tile | once | change | lower in |
|---|---|---|---|---|
| **default settings**, median | 7.65 ms | 7.36 ms | -0.29 | 30 of 37 |
| mean | 7.83 | 7.57 | -0.27 | 20 of 37 |
| p99 | 10.08 | 10.08 | 0 | |
| packet walk | 2.47 | 1.62 | -0.85 | 37 of 37 |
| GPU | 5.15 | 5.18 | +0.03 | 14 of 37 |
| wait for GPU | 1.71 | 3.23 | +1.52 | 3 of 37 |
| **`CZ_VK_NO_PAR_RECORD=1`**, median | 6.97 | 5.91 | -1.07 | 32 of 44 |
| packet walk | 2.43 | 1.59 | -0.84 | 44 of 44 |
| GPU | 5.26 | 4.80 | -0.46 | 34 of 44 |

The walk saves the same 0.85 ms both times, but with the default settings it turns into
waiting for the GPU. 0 unexpected scenes. The two runs are not an A/B of parallel recording.

## Owed

* macOS: the picture check, and both rows above again on AC and an idle machine, with
  parallel recording A/B'd as well.
* ~~`CZ_PM4_TILE_ONCE` in `cz_defaults.env` does nothing~~ Fixed 2026-12-21: it was read in a
  static initialiser, before `main()` applies that file.
* Interiors and cinematics, by the picture check or by eye.
* A person playing it. It became the default before that, by the user's decision.
* The PM4 oracles (`measurement.md`) need the `.xtr` captures, which the machine this was
  built on does not have. `CZ_PM4_TILE_ONCE=0` takes the old path.
