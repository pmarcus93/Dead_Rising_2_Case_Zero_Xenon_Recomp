#!/usr/bin/env python3
"""What each frame thread cost at the start and at the end of a crowd run.

WHY THIS EXISTS. crowd_bench.py scores a whole soak as one number, and on the iPad one soak
holds two different machines: the first seconds at full clock and the rest after the clock has
dropped (docs/ipad.md). This reads the `[counters]` lines of a run made with
CZ_THREAD_COUNTERS=<frames> and splits the soak, so that "more work" (instructions a frame),
"slower work" (cycles per instruction) and "a slower clock" can be told apart.

It places a counter line in time through the frame trace: both count presented frames. The
soak is counted back from the end of the trace, as crowd_bench.py does. The first window is the
soak's first --edge seconds and the last one its final --edge seconds; a counter line belongs to
the window that holds the middle of the frames it covers. CPI is the thread's total over both
kinds of core, so compare it only between windows with a similar slow share.

Usage: python3 tools/thread_counters_report.py [--edge 12] [--timeline] RUN_DIR [RUN_DIR ...]
"""

import argparse
import json
import re
import statistics
import sys
from pathlib import Path

from crowd_bench import read_trace

# cz-guard is several threads under one name: its row is their sum (see window()).
THREADS = ("Main Thread", "Draw Thread", "cz-pump", "cz-draw", "cz-guard")
LINE = re.compile(
    r"^\[counters\] frame (\d+)  (.+?)\s+([\d.]+) ms\s+([\d.]+) M instr\s+CPI ([\d.]+)\s+"
    r"fast ([\d.]+) GHz\s+slow ([\d.]+) GHz\s+slow share\s+(\d+)%")
ENERGY = re.compile(r"^\[counters\] frame (\d+)  process CPU energy\s+([\d.]+) W\s+([\d.]+) mJ")
HEAT = re.compile(r"^\[heat\] (\w+), low power mode (\w+)")


def load(run_dir):
    """(soak seconds, trace rows with a time "t" from the soak's start, counters, energy, heat).
    Counter and heat times are on the same clock."""
    meta = json.loads((run_dir / "meta.json").read_text())
    every = int(meta["env"].get("CZ_THREAD_COUNTERS", 0))
    if not every:
        raise RuntimeError("this run was made without CZ_THREAD_COUNTERS")
    rows = read_trace(run_dir / "frames.tsv")
    t = 0.0
    for r in rows:
        t += r["wall"] / 1000
        r["t"] = t
    start = t - meta["soak_s"]
    for r in rows:
        r["t"] -= start
    when = {r["frame"]: r["t"] for r in rows}

    def middle(frame):
        a, b = when.get(frame - every), when.get(frame)
        return None if a is None or b is None else (a + b) / 2

    counters, energy, heat, now = {}, [], [], None
    for line in (run_dir / "run.log").read_text(errors="replace").splitlines():
        if m := LINE.match(line):
            now = middle(int(m[1]))
            if now is not None and m[2] in THREADS:
                counters.setdefault(m[2], []).append((now, *map(float, m.groups()[2:])))
        elif m := ENERGY.match(line):
            t_mid = middle(int(m[1]))
            if t_mid is not None:
                energy.append((t_mid, float(m[2]), float(m[3])))
        elif m := HEAT.match(line):
            heat.append((now, m[1], m[2]))
    return meta["soak_s"], rows, counters, energy, heat


def mean(samples, lo, hi):
    """The mean of each column over the samples in [lo, hi), or None when there are none."""
    inside = [s[1:] for s in samples if lo <= s[0] < hi]
    if not inside:
        return None
    out = [statistics.fmean(c) for c in zip(*inside)]
    if len(out) == 6:   # a thread: ms, instructions, CPI, fast GHz, slow GHz, slow share
        # A clock counts for the time spent at it; a line reads 0.00 GHz for a kind of core
        # the thread did not touch.
        for i, share in ((3, lambda r: 100 - r[5]), (4, lambda r: r[5])):
            weights = [(r[0] * share(r), r[i]) for r in inside if r[i] > 0]
            total = sum(w for w, _ in weights)
            out[i] = sum(w * g for w, g in weights) / total if total else 0.0
    return out


def window(rows, counters, energy, lo, hi):
    f = [r for r in rows if lo <= r["t"] < hi]
    if not f:
        raise RuntimeError("no frames in this window: the trace is shorter than the soak")
    wall = statistics.fmean(r["wall"] for r in f)
    e = mean(energy, lo, hi) or [float("nan")] * 2
    print(f"     {1000 / wall:5.1f} fps  GPU {statistics.fmean(r['gpu'] for r in f):5.2f} ms  "
          f"draws {statistics.median(r['draws'] for r in f):.0f}  CPU {e[0]:.2f} W  "
          f"{e[1]:.1f} mJ a frame  over 17.5 ms {sum(r['wall'] > 17.5 for r in f) / len(f):.0%}")
    for name in THREADS:
        c = mean(counters.get(name, []), lo, hi)
        if c and name == "cz-guard":
            lines = [sum(lo <= x[0] < hi for x in counters.get(k, [])) for k in (name, "cz-draw")]
            threads = max(1, round(lines[0] / max(1, lines[1])))
            c[0], c[1] = c[0] * threads, c[1] * threads
        print(f"     {name:12} " + (
            f"{c[0]:6.2f} ms {c[1]:6.2f} M instr  CPI {c[2]:.2f}  fast {c[3]:.2f} GHz  "
            f"slow {c[4]:.2f} GHz  slow share {c[5]:3.0f}%" if c else "no counter line"))


def report(run_dir, edge, timeline):
    soak, rows, counters, energy, heat = load(run_dir)
    used = dict(line.split("=", 1) for line in
                (run_dir / "settings.txt").read_text().splitlines()
                if "=" in line and not line.startswith("#"))
    print(f"== {run_dir}\n   {used.get('res_w')}x{used.get('res_h')} metalfx "
          f"{used.get('metalfx')} cap {used.get('fps_cap')}, soak {soak:.0f} s")
    if heat:
        inside = [h for h in heat if h[0] is not None and h[0] >= 0] or heat
        print(f"   heat: {heat[0][1]} at launch, {inside[0][1]} entering the crowd, "
              f"{heat[-1][1]} at the end; low power mode {'/'.join(sorted({h[2] for h in heat}))}")
    for title, lo, hi in (("first", 0, edge), ("last", soak - edge, soak + 1)):
        print(f"   {title} {edge:g} s of the crowd")
        window(rows, counters, energy, lo, hi)
    main = counters.get("Main Thread", [])
    # Against the run's best clock, walk included: the drop can come before the crowd does.
    full = max((c[4] for c in main), default=0)
    main_fast = [c for c in main if c[4] > 0]
    slow = [c[0] for c, after in zip(main_fast, main_fast[1:]) if max(c[4], after[4]) < 0.8 * full]
    print(f"   Main Thread's fast cores fell under 80% of the run's best clock ({full:.2f} GHz): "
          + (f"{slow[0]:+.0f} s from the start of the crowd" if slow else "never"))
    if timeline:
        for lo in range(0, int(soak), 10):
            c, e = mean(main, lo, lo + 10), mean(energy, lo, lo + 10)
            f = [r["wall"] for r in rows if lo <= r["t"] < lo + 10]
            if c and e and f:
                print(f"     {lo:4d} s {1000 / statistics.fmean(f):5.1f} fps  Main {c[0]:5.2f} ms "
                      f"{c[1]:5.1f} M  fast {c[3]:.2f} GHz  slow share {c[5]:3.0f}%  "
                      f"{e[0]:.2f} W")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    ap.add_argument("--edge", type=float, default=12, help="seconds in each window (default 12)")
    ap.add_argument("--timeline", action="store_true", help="also one line per 10 s")
    ap.add_argument("dirs", nargs="+", type=Path)
    args = ap.parse_args()
    for d in args.dirs:
        try:
            report(d, args.edge, args.timeline)
        except (OSError, RuntimeError) as e:
            sys.exit(f"{d}: {e}")


if __name__ == "__main__":
    main()
