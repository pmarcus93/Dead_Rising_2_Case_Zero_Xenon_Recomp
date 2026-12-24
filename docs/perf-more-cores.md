# Better use of many cores (2026-12-23)

The question: can the port run faster on a computer with more cores by spreading its work
better? The answer: the remaining gains came from doing LESS on the two threads that bound the
frame, not from handing more work to other threads.

Machine: Windows laptop, i5-13420H (4 performance and 4 efficiency cores), RTX 4050. Windowed
1920x1080, shadows high, VSync, cap and MSAA off, `config/part80_crowd_route.seq`, about 4,300
draws. "Eco" is the maker's power-saving mode, "balanced" its normal one.

## Result

Whole runs of the build before and after, alternated, three a side:

| | before | after | |
|---|---|---|---|
| balanced, mean frame | 13.05 ±0.21 ms | 12.06 ±0.11 ms | **-7.6%** |
| balanced, p99 | 17.74 ±0.55 | 17.32 ±0.24 | within noise |
| eco, mean frame | 20.35 ±0.09 ms | 19.33 ±0.45 ms | **-5.0%** |
| eco, at 4,200 draws | 19.80 ±0.10 | 18.70 ±0.49 | **-5.6%** |
| eco, p99 | 29.00 ±1.47 | 28.57 ±1.26 | within noise |

## Where the frame goes

The game uses about 6 cores. In eco, of a ~20 ms frame, the renderer thread (`cz-draw`) was
busy 18.4 ms before and 17.2 after; the guest Main Thread about 17 ms in both. After these
changes the two are level, so work removed from `cz-draw` alone no longer shows in the frame
time. The Main Thread's profile is flat (no function above 4%), and it is one guest thread:
the port cannot split it.

## Kept (each has a control)

Measured by alternating the switch every 50 frames inside one run (`CZ_AB`, `tools/ab_blocks.py`),
with a switch nothing reads (`NULL`) as the noise floor.

| change | control | mean frame |
|---|---|---|
| The walk writes a constant screen-extent answer itself instead of queueing three stores per event to the renderer thread | `CZ_PM4_EXTENT_DIRECT=0` | eco -0.99 ±0.18 ms |
| A run of vertex constants that rewrites the same values (39% of runs) is dropped, so the renderer's constant memo can hit | `CZ_PM4_SKIP_SAME_CONST=0` | eco -0.71 ±0.22 |
| The command walk runs again right after a vblank interrupt, which is what releases it, instead of sleeping to the next one | `CZ_VBLANK_REWALK=0` | eco -0.22 ±0.26, -0.25 ±0.28; balanced -0.08 ±0.12, -0.24 ±0.08 |
| The two pump threads' counters and cursors no longer share cache lines | none | not priced alone |
| Entering a guest critical section no longer reads the clock (~2,200 a frame) for a trace that is off | none | not priced alone; the clock was 0.8% of the Main Thread's samples |

**Correction, 2026-12-24: dropping the unchanged constant runs stretched zombie polygons.** A
skinned draw copies its bones only up to the end of the last burst the guest wrote. A mesh with
12 bone registers was copied, then a mesh with 20 arrived whose values were already in the
register file. The run was dropped, the version did not move, and the second mesh reused the
12-register copy; its other bones were whatever the arena held. The renderer now also compares
the extent the dropped run reports with the copy's length (`CZ_VK_PALETTE_BOUND_CHECK=0` is the
control). Crowd route on a Mac: 9 to 117 such draws a run without the check, none with
`CZ_PM4_SKIP_SAME_CONST=0`. With the check, 266 came up in three runs and none was served short.
The verifiers missed it because they compare a copy only up to the length it claims: a check
that trusts the length cannot find a wrong length. The -0.71 ms above was not measured again;
the check costs one comparison a draw and refuses about one reuse in 10,000.

`CZ_VBLANK_REWALK` has a caveat: in balanced mode its p99 read worse twice (+0.95 ±0.54,
+0.75 ±0.40 ms) while the mean improved. The whole build's p99 is not worse than before.

## Tried and removed

| idea | result |
|---|---|
| Hash each 1 KB block of guest memory once a frame instead of ~3 times (79 MB of guards cover 25 MB) | It engaged (65% of blocks reused) and gained nothing: +0.04 ±0.28. The repeats were probably already cache hits; the cost is the first read |
| Not hashing at all (a ceiling, draws stale geometry) | -1.38 ±0.19: the most any guard work could return |
| Non-temporal prefetch in the guard (`CZ_VK_GUARD_NTA`, an older arm) | +0.30 ±0.23 |
| Record each pass's leftover draws on a worker | eco -0.06 ±0.44; balanced -0.33 ±0.14, then -0.08 ±0.08 on the repeat |
| Raise the priority of `cz-pump` and `cz-draw` | mean -0.28, -0.21, 0.00; p99 worse in all three runs (+0.6 to +1.7) |
| Prefetch the stream tables' next entries | +0.01 ±0.17 |
| Bring late frames forward with the cap off | +0.10 ±0.23 |
| PGO on the recompiled code and the runtime | Main Thread -1%, `cz-draw` -5.6%, frame at 4,200 draws -0.30 with a spread of 0.56, p99 34.1 against 28.4 ms |

PGO was asked again because part 116's null predates the register locals, which removed the
reason given for it. The null stands (gotcha 563).

## Second round: the recompiled code itself

The Main Thread is flat, so the next question was what every guest function pays for.

**Kept: `volatile` only where a loop may be waiting** (`CZ_PPC_PLAIN`, Windows only for now;
`tools/plain_guest_access.py` has the rule and why it is enough). The recompiler makes all
704,542 guest accesses `volatile`; 27,893 need it. Whole runs, alternated, four a side:

| | volatile | plain | difference (paired) |
|---|---|---|---|
| balanced, mean frame | 12.34 ms | 11.65 ms | -0.69 ±0.05 |
| balanced, at 4,200 draws | 11.85 | 11.37 | **-0.48 ±0.14** |
| balanced, p99 | 17.42 | 15.63 | -1.78 ±0.25 |
| balanced, Main Thread busy | 10.97 | 10.10 | -0.88 ±0.14 |
| eco, mean frame | 20.07 | 19.16 | -0.91 ±0.53 |
| eco, at 4,200 draws | 19.55 | 18.41 | **-1.14 ±0.34** |
| eco, p99 | 29.05 | 26.66 | -2.39 ±1.18 |
| eco, Main Thread busy | 17.93 | 15.71 | -2.22 ±0.58 |

The balanced runs drew 2% less in the plain build, so read the 4,200-draw rows. They were
faster in all eight pairs. The first version of the rule was wrong: it asked whether an
address changes in the loop, not whether it changes on the way round that waits, so
`while (!*p); ++p;` lost its `volatile`. `--test` holds nine loops with a known answer; that
version fails two of them.

**Tried and removed:**

| idea | result |
|---|---|
| Compare a vertex guard's hash only with one of its own kind | Hashing fell from 77 to 27 MB a frame, and **spikes on screen**. The existing comparison is wrong (a sampled hash against an exact one, so an unchanged stream latches "needs exact"), but that false latch covers the 78 to 400 KB buffers the title rewrites in part. `CZ_VK_VERIFY_STALE=1`: 92 draws from an old copy, up to 11 frames in a row, against 2 of one frame. A denser sample (256 pieces of 64 bytes) still left 13 |
| Copy the 150 most-called small functions into their callers (4,966 calls) | Main Thread 16.81 against 16.89 ms, three runs |
| Drop a floating-point mode switch the next code cannot notice (46,605 to 31,404) | Main Thread 17.19 against 16.89 ms, three runs |
| The Main Thread runs a queued job instead of waiting for it | -0.20 ±0.39 ms |

## What was checked, and what was not

For `CZ_PPC_PLAIN`: `--smoke`, the draw-order gate, the ring trace (no truncation), validation
(the same three messages as before) and title-screen pixel hashes, which agreed with the old
build as often (11 and 11 frames) as two runs of the old build did (12). **Not checked: a long
session, cutscenes, interiors, macOS or Linux.** What a wrong answer would look like is a rare
freeze with one core busy; `-DCZ_PPC_PLAIN=OFF` is the first bisection.

For the first round:


Checked: `--smoke`; the draw-order gate, 4,658 crowd frames and 0 failures; the PM4 ring trace,
no truncation; Vulkan and sync validation, the same three messages as the build before and no
sync hazard; title-screen pixel hashes at matching draw fingerprints, which agreed as often
between old and new (17 of 35, 21 of 45) as between two runs of the old build (17 of 38).

Not checked: the A1/A5 kernel-call gate and the capture oracles (the captures are not on this
machine), macOS and Linux builds, cutscenes, interiors, a long session, and a person looking
at the picture.
