"""Read a run that alternated one switch (CZ_AB=<switch>:<N>, runtime/cpu/ab_arm.h).

WHY PAIRED BLOCKS. A laptop's clock drifts by more than most changes are worth, so two runs
cannot be compared at the 0.2 ms level, but a block of frames can be compared with the blocks on
either side of it. Each ON block (even) is read against the mean of its two OFF neighbours; the
first and last 12 frames of a block are dropped, because a frame in flight belongs to both arms.
Only the crowd is scored (--min-draws). A run with a constant arm is the null: it must read ~0.

    python tools/ab_blocks.py <N> <frame-trace.tsv> [more.tsv ...] [--min-draws 2800]
    python tools/ab_blocks.py 60 trace.tsv --arms CZ_FOO,CZ_BAR,NULL     # switches that took turns

Several traces are pooled into one estimate as well as listed. `change` is ON minus OFF, so a
negative number is a faster frame; the standard error is over blocks.
"""
import argparse, statistics as st
a = argparse.ArgumentParser(); a.add_argument("n", type=int); a.add_argument("traces", nargs="+")
a.add_argument("--min-draws", type=int, default=2800)
a.add_argument("--arms", default="arm"); o = a.parse_args(); N = o.n
pct = lambda v, p: sorted(v)[min(len(v) - 1, int(p * len(v)))]
COLS = (("mean", "wallUs", st.mean), ("median", "wallUs", st.median), ("p95", "wallUs", lambda v: pct(v, .95)),
        ("p99", "wallUs", lambda v: pct(v, .99)), ("walk", "walkUs", st.mean), ("gpu", "gpuUs", st.mean))
ARMS = o.arms.split(","); pool = {(x, c[0]): ([], []) for x in ARMS for c in COLS}
def show(tag, res):
    n = len(res["mean"][0])
    print(f"{tag}: {n} on-blocks of {N} frames")
    if n < 3: return print("   too few blocks to read")
    for k, _, _ in COLS:
        off, on = res[k]; d = [y - x for x, y in zip(off, on)]
        print(f"   {k:7} off {st.mean(off):6.2f}  on {st.mean(on):6.2f}  change {st.mean(d):+.2f} +/- {st.stdev(d)/n**.5:.2f} ms  lower in {sum(x < 0 for x in d)}/{n}")
for path in o.traces:
    rows = [l.split() for l in open(path) if l[0] != "#"]; ix = {k: i for i, k in enumerate(rows[0])}; B = {}
    for r in rows[1:]:
        if len(r) == len(rows[0]) and 12 <= int(r[0]) % N < N - 12 and 0 < int(r[ix["wallUs"]]) < 500000:
            B.setdefault(int(r[0]) // N, []).append(r)
    draws = {b: st.median(int(r[ix["draws"]]) for r in v) for b, v in B.items() if len(v) >= (N - 24) * .9}
    for t, arm in enumerate(ARMS):
        ok = [b for b in draws if b % 2 == 0 and (b >> 1) % len(ARMS) == t and all(draws.get(x, 0) >= o.min_draws for x in (b - 1, b, b + 1))]
        res = {}
        for k, col, f in COLS:
            val = lambda b: f([int(r[ix[col]]) / 1000 for r in B[b]])
            res[k] = ([(val(b - 1) + val(b + 1)) / 2 for b in ok], [val(b) for b in ok])
            pool[arm, k][0].extend(res[k][0]); pool[arm, k][1].extend(res[k][1])
        show(path.replace("\\", "/").split("/")[-1] + " " + arm, res)
if len(o.traces) > 1:
    for arm in ARMS: show("ALL " + arm, {c[0]: pool[arm, c[0]] for c in COLS})
