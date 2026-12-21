# Drawing the tiled scene once (`CZ_PM4_TILE_ONCE`)

**State (2026-12-21): built, measured on Windows, OFF by default.** Not yet built or
measured on macOS or Linux, and not yet played through by a person.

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
the title's own rule and checked as the second run arrives; a mismatch is printed as
`UNEXPECTED` and turns the arm off for the rest of the run.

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

## Owed

* macOS: build it, repeat the picture check, measure on an idle machine with
  `python3 tools/crowd_bench.py tile-once` (`measurement.md`). The renderer path is shared;
  the GPU side is not (tile memory, chunk splits), so no number above transfers.
* Interiors and cinematics, by the picture check or by eye.
* A person playing it before it becomes the default.
* The PM4 oracles (`measurement.md`) need the `.xtr` captures, which the machine this was
  built on does not have. With the variable unset the walk takes its old path.
