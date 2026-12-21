#!/usr/bin/env python3
"""Title-screen frame pacing benchmark: boot, idle at the title, score what the F6 graph saw.

WHY THIS EXISTS. Every frame-time route this port owns needs a load and scripted input
(the DebugJump recipe, tools/part80_crowdroute.sh), which makes a pacing check a several-
minute errand. The title screen needs neither: the game reaches it with no input, and
behind the logo it plays a 3D scene (the `700_prologue_intro` cinematic, a street of
walking zombies) at a steady ~2,450 draws, with a ~3,050-draw frame every couple of
seconds. That is a good, repeatable load for PACING and STABILITY work: missed vblanks,
scheduling stalls, a present path that lands frames either side of their refresh.

It is NOT the workload for throughput claims. The crowd route renders ~9,000-10,000 draws,
and at that scale the frame budget orders its costs differently (gotcha 222): a change
the title scores as a dead heat can matter at the crowd and vice versa. Use this for
"is the line flat", the crowd route for "is it faster".

WHAT "GREEN" MEANS, from runtime/host/pacing_graph.cpp. Each frame's interval is rounded
to a whole number of display refreshes (its "hold"). The window's most common hold is the
mode; a frame at the mode is green, any other is red. So a flat green line says every
frame stayed on screen equally long, not that the game is fast: at a 30 fps cap a slow
machine can be all green. This script scores both: the green share (pacing) and the
frame rate and percentiles (speed). With no known refresh the graph's rule is "within
1 ms of the median", and this script uses the same rule there.

WHERE THE NUMBERS COME FROM. The runtime's CZ_PACING_LOG writes every sample the F6 graph
is fed: one P line per present call (frame, draws, the engine state) and, where
VK_KHR_present_wait is on, one D line per present reaching the display. The display
interval is what the graph plots and what this script scores; with present_wait off both
fall back to present-call (CPU) intervals and say so, because a capped game calls present
on a steady beat and a CPU line can be flat over a display that judders. The run window
starts `--warmup` seconds after the engine enters FrontEnd (the transition itself has a
48-draw frame and a 55 ms hitch that are the load, not the title) and lasts `--seconds`.

THE RUN IS YOUR OWN CONFIGURATION. Resolution, cap, VSync, MSAA, MetalFX and window mode
come from cz_settings.txt (or `--settings FILE`, passed as CZ_SETTINGS_FILE); the script
sets only CZ_PACING_GRAPH=1 (the F6 graph is shown for the whole run), CZ_PACING_LOG and
CZ_SPEEDRUN_TRACE (to see FrontEnd), plus whatever `--env` adds. The settings in force are
read back from the run's log into the summary, so two summaries that disagree about the
configuration say so. Leave the machine alone during a run: focus changes and input are
not part of the benchmark.

THE GRAPH SETS ONE TRAP OF ITS OWN. A cap that does not divide the refresh rate cannot
hold every frame equally long: 60 fps on 144 Hz holds 2 and 3 refreshes and is about 40%
red however well it is paced. So the summary adds a CADENCE line, which scores what a
fractional ratio can get right: the share of holds that are floor or ceil of the ratio
(60 on 144: 2 or 3; a 1 or a 4 is a frame that fell the wrong side of a refresh), and
PATTERN BREAKS, frames whose hold differs from the hold one pattern length earlier (the
ratio's reduced denominator: 5 for 144/60, 4 for 75/60). A paced fractional cadence
repeats exactly; unscheduled FIFO rotates its pattern at random, which is the uneven
motion. Present pacing (CZ_VK_PRESENT_PACING, docs/present-pacing.md) schedules these
where the driver offers a target time; the run's [pace] lines in the summary say whether
it engaged.

AND THE METER HAS NOT YET BEEN SHOWN ABLE TO FAIL ON A MAC (gotcha 30). The positive
control, a 60 fps cap into a 75 Hz LG ultrawide on the M4 Pro (2026-12-21), scored 99.84%
green at a steady 16.0 ms display interval, which a fixed 75 Hz scanout cannot produce:
either the display ran variable refresh or MoltenVK's present_wait completion is not the
scanout time. On any new machine, run that control first (`--env CZ_FPS_CAP=60` on a
refresh 60 does not divide) and see red before trusting a green line.

A/B DISCIPLINE (docs/measurement.md): same binary, the arms alternated, several runs a
side. `--runs N` repeats; `--env` sets a control arm; `compare` puts two sets side by side.

Usage:
  python3 tools/title_bench.py [run] [--seconds 60] [--warmup 5] [--runs 1] [--label L]
                               [--exe PATH] [--settings FILE] [--env K=V ...] [--out DIR]
  python3 tools/title_bench.py analyze RUN_DIR [RUN_DIR ...]
  python3 tools/title_bench.py compare SET_A SET_B
A RUN_DIR holds pacing.log + run.log; a SET is a run directory or a directory of them.
Output goes to ~/DR2CZ-troubleshooting/title-bench/<time>[-label]/run<N>/ by default.
"""

import argparse
import json
import math
import os
import platform
import re
import statistics
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
FRONTEND_MARK = "state -> FrontEnd"
STATE = "FrontEnd"


# --------------------------------------------------------------------------- running


def default_exe():
    name = "cz_runtime.exe" if os.name == "nt" else "cz_runtime"
    return REPO / "runtime" / "build" / name


def git_describe():
    """The checkout's commit and whether the tree is dirty, so a summary names its build.
    It names the SOURCE, not the binary: a binary not rebuilt since a checkout differs."""
    try:
        rev = subprocess.run(["git", "-C", str(REPO), "rev-parse", "--short", "HEAD"],
                             capture_output=True, text=True, timeout=10).stdout.strip()
        dirty = subprocess.run(["git", "-C", str(REPO), "status", "--porcelain",
                                "--untracked-files=no"],
                               capture_output=True, text=True, timeout=10).stdout.strip()
        return rev + ("-dirty" if dirty else "") if rev else "unknown"
    except (OSError, subprocess.SubprocessError):
        return "unknown"


def stop(proc):
    """Ask, then insist. The pacing log is flushed every 64 lines, so a hard stop loses at
    most its last second, which lies after the scored window (see the slack in run_once)."""
    if proc.poll() is not None:
        return
    proc.terminate()
    try:
        proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait(timeout=5)


def run_once(args, run_dir, extra_env):
    run_dir.mkdir(parents=True, exist_ok=True)
    log_path = run_dir / "run.log"
    pacing_path = run_dir / "pacing.log"
    env = dict(os.environ)
    env.update({
        "CZ_PACING_GRAPH": "1",
        "CZ_PACING_LOG": str(pacing_path),
        "CZ_SPEEDRUN_TRACE": "1",
    })
    if args.settings:
        env["CZ_SETTINGS_FILE"] = str(Path(args.settings).resolve())
    env.update(extra_env)

    exe = Path(args.exe).resolve()
    print(f"[bench] {run_dir.name}: starting {exe}")
    with open(log_path, "wb") as log:
        # The executable's own directory, where a dev build keeps cz_defaults.env.
        proc = subprocess.Popen([str(exe)], cwd=str(exe.parent), env=env,
                                stdout=log, stderr=subprocess.STDOUT)
        try:
            t_start = time.monotonic()
            t_frontend = None
            pos, tail = 0, b""   # read the log incrementally: it grows to megabytes
            while t_frontend is None:
                if proc.poll() is not None:
                    raise RuntimeError(f"the game exited (code {proc.returncode}) before "
                                       f"the title screen; see {log_path}")
                if time.monotonic() - t_start > args.boot_timeout:
                    raise RuntimeError(f"no FrontEnd within {args.boot_timeout} s (a first "
                                       f"run builds the shader cache: raise --boot-timeout); "
                                       f"see {log_path}")
                time.sleep(0.25)
                with open(log_path, "rb") as f:
                    f.seek(pos)
                    chunk = f.read()
                pos += len(chunk)
                # Keep the previous read's tail: the mark can straddle two reads.
                if FRONTEND_MARK.encode() in tail + chunk:
                    t_frontend = time.monotonic()
                tail = (tail + chunk)[-len(FRONTEND_MARK):]
            print(f"[bench] {run_dir.name}: title screen after "
                  f"{t_frontend - t_start:.1f} s; scoring {args.seconds} s after a "
                  f"{args.warmup} s warmup")
            # 3 s of slack past the window: the log's last unflushed lines fall in it.
            deadline = t_frontend + args.warmup + args.seconds + 3
            while time.monotonic() < deadline:
                if proc.poll() is not None:
                    raise RuntimeError(f"the game exited (code {proc.returncode}) during "
                                       f"the run; see {log_path}")
                time.sleep(0.25)
        finally:
            stop(proc)

    meta = {
        "label": args.label or "",
        "exe": str(exe),
        "source": git_describe(),
        "host": platform.platform(),
        "warmup_s": args.warmup,
        "seconds": args.seconds,
        "env": extra_env,
        "settings_file": env.get("CZ_SETTINGS_FILE", ""),
        "when": time.strftime("%Y-%m-%d %H:%M:%S"),
    }
    (run_dir / "meta.json").write_text(json.dumps(meta, indent=2))
    return analyze_run(run_dir)


# --------------------------------------------------------------------------- analysis

# Startup lines that describe the configuration in force, kept whole so the summary
# carries the runtime's own wording. One line per pattern (the first: a swapchain rebuild
# repeats its line), except [defaults], which prints one line per variable.
CONFIG_PATTERNS = [re.compile(p) for p in (
    r"^\[settings\] ",
    r"^\[defaults\] ",
    r"^\[vk\] device: ",
    r"^\[vk\] driver: ",
    r"^\[vk\] internal resolution \S+ from ",
    r"^\[vk\] msaa=",
    r"^\[vk\] frames in flight",
    r"^\[vk\] swapchain \d+x\d+, ",      # the one naming the present mode, not "caps:"
    r"^\[pace\] display refresh",
    r"^\[pace\] present pacing",
    r"^\[pace\] present timing",
    r"^\[pace\] cap .* Hz: ",
    r"^\[metalfx\] (ON|OFF)",
    r"^\[pacing\] present_wait",
)]


def config_lines(log_path):
    seen, out = set(), []
    try:
        with open(log_path, "r", errors="replace") as f:
            for line in f:
                line = line.rstrip("\n")
                k = next((i for i, p in enumerate(CONFIG_PATTERNS) if p.match(line)), None)
                if k is not None and (k == 1 or k not in seen):
                    seen.add(k)
                    out.append(line[:200])
    except OSError:
        pass
    return out


def percentile(sorted_vals, p):
    """Nearest-rank percentile of an already sorted list."""
    if not sorted_vals:
        return 0.0
    k = max(0, min(len(sorted_vals) - 1, math.ceil(p / 100.0 * len(sorted_vals)) - 1))
    return sorted_vals[k]


def mode_of(values):
    counts = {}
    for v in values:
        counts[v] = counts.get(v, 0) + 1
    return max(counts.items(), key=lambda kv: (kv[1], -kv[0]))[0] if counts else 0


def cap_value(text):
    """The P line's cap: two decimals since refresh-aware caps (28.80 for 144 Hz / 5),
    a whole number in older logs. Whole-valued caps come back as int, so summaries and
    labels read "60", not "60.0"."""
    v = float(text)
    return int(v) if v == int(v) else v


def parse_pacing(path):
    presents, display, resets = [], {}, set()
    with open(path, "r", errors="replace") as f:
        for line in f:
            p = line.split()
            try:
                if p[0] == "P" and len(p) >= 9:
                    presents.append({
                        "t": float(p[1]), "frame": int(p[2]), "id": int(p[3]),
                        "draws": int(p[4]), "cpu_ms": float(p[5]),
                        "hz": int(p[6]), "cap": cap_value(p[7]), "state": p[8],
                    })
                elif p[0] == "D" and len(p) >= 4:
                    display[int(p[2])] = float(p[3])
                elif p[0] == "X" and len(p) >= 3:
                    resets.add(int(p[2]))
            except (ValueError, IndexError):
                continue   # a line cut short by the stop
    return presents, display, resets


def cadence(holds, hz, cap):
    """Score holds against the cap's ideal cadence on this refresh. ratio = hz / cap
    refreshes a frame; ok = holds equal to floor or ceil of it; a break = a hold unlike the
    one `period` frames earlier, period being the ratio's reduced denominator (capped at 12:
    a ratio like 144/63 has no short pattern to repeat, and breaks are then not scored)."""
    from fractions import Fraction
    out = {"ratio": 0.0, "period": 0, "ok_pct": 0.0, "breaks": -1, "breaks_pct": -1.0}
    if not holds or hz <= 0 or cap <= 0 or cap >= hz:
        return out
    # From the cap's text, not its float: Fraction(28.8) is a binary fraction, and
    # 144 / 28.8 must come out exactly 5.
    ratio = (Fraction(hz) / Fraction(str(cap))).limit_denominator(64)
    lo, hi = math.floor(ratio), math.ceil(ratio)
    out["ratio"] = round(float(ratio), 4)
    out["ok_pct"] = round(100.0 * sum(1 for h in holds if h in (lo, hi)) / len(holds), 3)
    period = ratio.denominator
    if period <= 12 and len(holds) > period:
        n = len(holds) - period
        b = sum(1 for i in range(period, len(holds)) if holds[i] != holds[i - period])
        out.update(period=period, breaks=b, breaks_pct=round(100.0 * b / n, 3))
    return out


def analyze_run(run_dir):
    run_dir = Path(run_dir)
    meta = {}
    if (run_dir / "meta.json").exists():
        meta = json.loads((run_dir / "meta.json").read_text())
    warmup_ms = float(meta.get("warmup_s", 5)) * 1000
    seconds = float(meta.get("seconds", 60))

    presents, display, resets = parse_pacing(run_dir / "pacing.log")
    title = [r for r in presents if r["state"] == STATE]
    if not title:
        states = sorted({r["state"] for r in presents})
        raise RuntimeError(f"{run_dir}: no present tagged {STATE} (states seen: {states}). "
                           f"'?' only means the speedrun block is off (CZ_SPEEDRUN_BLOCK=0)")
    t0 = title[0]["t"] + warmup_ms
    t1 = t0 + seconds * 1000
    win = [r for r in title if t0 <= r["t"] < t1]
    if not win:
        raise RuntimeError(f"{run_dir}: the title lasted under the warmup")
    span_s = (win[-1]["t"] - win[0]["t"]) / 1000.0

    # Display intervals where every present in the window has one; otherwise the CPU
    # fallback, as the graph does. A present whose wait timed out (X) has no interval.
    with_d = [r for r in win if r["id"] in display]
    use_display = len(with_d) >= 0.9 * len(win)
    if use_display:
        samples = [(r, display[r["id"]]) for r in with_d]
        source = "DISPLAY"
    else:
        samples = [(r, r["cpu_ms"]) for r in win if r["cpu_ms"] > 0]
        source = "CPU"
    ms = [m for _, m in samples]
    if not ms:
        raise RuntimeError(f"{run_dir}: no intervals in the window")

    hz = mode_of([r["hz"] for r in win])
    cap = mode_of([r["cap"] for r in win])
    hz_changes = len({r["hz"] for r in win})
    refresh_ms = 1000.0 / hz if hz > 0 else 0.0
    med = statistics.median(ms)

    # The graph's colouring (pacing_graph.cpp Render): holds rounded to refreshes and
    # clamped to 1..7, green = the mode; with no refresh, green = within 1 ms of median.
    if refresh_ms > 0:
        holds = [min(7, max(1, int(round(m / refresh_ms)))) for m in ms]
        mode_hold = mode_of(holds)
        green = [h == mode_hold for h in holds]
        hist = {}
        for h in holds:
            hist[h] = hist.get(h, 0) + 1
    else:
        holds, mode_hold, hist = [], 0, {}
        green = [abs(m - med) < 1.0 for m in ms]

    # CADENCE (see the docstring): what a fractional ratio can get right.
    cad = cadence(holds, hz, cap)

    red_idx = [i for i, g in enumerate(green) if not g]
    # The longest run of consecutive green frames, in seconds of display time.
    best = cur = 0.0
    for m, g in zip(ms, green):
        cur = cur + m if g else 0.0
        best = max(best, cur)

    srt = sorted(ms)
    mean = statistics.fmean(ms)
    draws = sorted(r["draws"] for r, _ in samples)
    cpu = sorted(r["cpu_ms"] for r in win if r["cpu_ms"] > 0)
    worst = sorted(samples, key=lambda s: -s[1])[:5]

    warnings = []
    if source == "CPU":
        warnings.append("present_wait is off or not delivering: these are present-CALL "
                        "intervals, which can be flat while the display judders")
    if hz_changes > 1:
        warnings.append(f"the refresh rate changed during the window "
                        f"({sorted({r['hz'] for r in win})} Hz)")
    if cad["ratio"] and abs(cad["ratio"] - round(cad["ratio"])) > 1e-3:
        warnings.append(f"cap {cap} does not divide {hz} Hz: holds alternate by design, so "
                        f"red is expected; read the CADENCE line instead")
    # A SHORT WINDOW is not a measurement. Seen on Windows (2026-12-21): any process that
    # takes focus (even a console window opening) minimises a borderless-fullscreen game,
    # the swapchain goes to 0x0 and presents stop, so two runs scored ~4.5 s of 60. Their
    # numbers are kept but flagged, and `compare` drops them.
    short = span_s < 0.9 * seconds
    if short:
        warnings.append(f"INVALID: only {span_s:.1f} s of the {seconds:.0f} s window has "
                        f"presents (window minimised or lost focus? look for "
                        f"'currentExtent 0x0' in run.log). Leave the machine alone")
    lost = sum(1 for r in win if r["id"] in resets)
    if lost:
        warnings.append(f"{lost} present wait(s) timed out in the window (X lines)")

    s = {
        "run": str(run_dir),
        "label": meta.get("label", ""),
        "source_rev": meta.get("source", ""),
        "env": meta.get("env", {}),
        "sample_source": source,
        "refresh_hz": hz,
        "cap_fps": cap,
        "window_s": round(span_s, 2),
        "frames": len(ms),
        "fps": round(1000.0 / mean, 2),
        "median_ms": round(med, 3),
        "mean_ms": round(mean, 3),
        "sd_ms": round(statistics.pstdev(ms), 3),
        "p1_ms": round(percentile(srt, 1), 3),
        "p99_ms": round(percentile(srt, 99), 3),
        "p999_ms": round(percentile(srt, 99.9), 3),
        "worst_ms": round(srt[-1], 3),
        "mode_hold": mode_hold,
        "holds": {str(k): v for k, v in sorted(hist.items())},
        "green_pct": round(100.0 * (len(green) - len(red_idx)) / len(green), 3),
        "red_frames": len(red_idx),
        "longest_green_s": round(best / 1000.0, 2),
        "cadence_ratio": cad["ratio"],
        "cadence_period": cad["period"],
        "cadence_ok_pct": cad["ok_pct"],
        "pattern_breaks": cad["breaks"],
        "pattern_breaks_pct": cad["breaks_pct"],
        "draws_median": int(statistics.median(draws)),
        "draws_min": draws[0],
        "draws_max": draws[-1],
        "cpu_present_median_ms": round(statistics.median(cpu), 3) if cpu else 0,
        "cpu_present_p99_ms": round(percentile(cpu, 99), 3) if cpu else 0,
        "worst_frames": [
            {"at_s": round((r["t"] - t0) / 1000.0, 2), "ms": round(m, 2),
             "draws": r["draws"], "frame": r["frame"]} for r, m in worst],
        "valid": not short,
        "warnings": warnings,
        "config": config_lines(run_dir / "run.log"),
    }
    (run_dir / "summary.json").write_text(json.dumps(s, indent=2))
    text = format_summary(s)
    (run_dir / "summary.txt").write_text(text + "\n")
    print(text)
    return s


def format_summary(s):
    lines = []
    title = f"== {Path(s['run']).name}"
    if s["label"]:
        title += f"  [{s['label']}]"
    lines.append(title + f"  source {s['source_rev']}")
    if s["env"]:
        lines.append("   env: " + " ".join(f"{k}={v}" for k, v in s["env"].items()))
    for c in s["config"]:
        lines.append("   " + c)
    cap = f"cap {s['cap_fps']}" if s["cap_fps"] else "cap OFF"
    lines.append(f"   {s['sample_source']} {s['refresh_hz']} Hz {cap}, "
                 f"{s['frames']} frames over {s['window_s']} s, "
                 f"draws {s['draws_min']}/{s['draws_median']}/{s['draws_max']} "
                 f"(min/median/max)")
    verdict = "GREEN LINE" if s["red_frames"] == 0 else f"{s['red_frames']} red"
    held = " ".join(f"{k}:{v}" for k, v in s["holds"].items())
    lines.append(f"   PACING  {verdict}: green {s['green_pct']:.2f}%, mode hold "
                 f"{s['mode_hold']} (held {held or 'n/a'}), longest green "
                 f"{s['longest_green_s']} s")
    if s.get("cadence_ratio"):
        brk = (f"{s['pattern_breaks']} pattern breaks ({s['pattern_breaks_pct']:.2f}%, "
               f"period {s['cadence_period']})" if s["pattern_breaks"] >= 0
               else "pattern breaks not scored (no short period)")
        lines.append(f"   CADENCE {s['cadence_ratio']:.4f} refreshes a frame: holds on "
                     f"cadence {s['cadence_ok_pct']:.2f}%, {brk}")
    lines.append(f"   SPEED   {s['fps']:.1f} fps, median {s['median_ms']:.2f} ms, "
                 f"SD {s['sd_ms']:.2f}, p1 {s['p1_ms']:.2f}, p99 {s['p99_ms']:.2f}, "
                 f"p99.9 {s['p999_ms']:.2f}, worst {s['worst_ms']:.2f}")
    lines.append(f"   CPU     present-call interval median {s['cpu_present_median_ms']:.2f} "
                 f"ms, p99 {s['cpu_present_p99_ms']:.2f}")
    lines.append("   worst   " + ", ".join(
        f"{w['ms']:.1f} ms at {w['at_s']} s ({w['draws']} draws)" for w in s["worst_frames"]))
    for w in s["warnings"]:
        lines.append(f"   WARNING {w}")
    return "\n".join(lines)


# --------------------------------------------------------------------------- sets


def run_dirs(path):
    path = Path(path)
    if (path / "pacing.log").exists():
        return [path]
    # One level of sets, or two: an alternated A/B keeps each run's set in its own
    # directory (A/r1/run1, A/r2/run1, ...), so a side is a directory of sets.
    return sorted({p.parent for p in list(path.glob("*/pacing.log")) +
                   list(path.glob("*/*/pacing.log"))})


def load_summary(run_dir):
    f = Path(run_dir) / "summary.json"
    return json.loads(f.read_text()) if f.exists() else analyze_run(run_dir)


SET_FIELDS = [
    ("green_pct", "green %", "{:.2f}"),
    ("red_frames", "red frames", "{:.0f}"),
    ("cadence_ok_pct", "on cadence %", "{:.2f}"),
    ("pattern_breaks_pct", "breaks %", "{:.2f}"),
    ("fps", "fps", "{:.1f}"),
    ("median_ms", "median ms", "{:.2f}"),
    ("sd_ms", "SD ms", "{:.2f}"),
    ("p99_ms", "p99 ms", "{:.2f}"),
    ("p999_ms", "p99.9 ms", "{:.2f}"),
    ("worst_ms", "worst ms", "{:.2f}"),
    ("draws_median", "draws", "{:.0f}"),
]


def set_report(summaries):
    """Per field: every run's value and the median across runs. Values are listed, not
    only pooled, because a bimodal arm shows as a spread and a median hides it (gotcha
    159)."""
    out = {}
    for key, _, _ in SET_FIELDS:
        # .get: summaries written before the cadence fields existed lack them.
        vals = [s.get(key, -1) for s in summaries]
        out[key] = (statistics.median(vals), vals)
    return out


def compare(a, b):
    sa = [load_summary(d) for d in run_dirs(a)]
    sb = [load_summary(d) for d in run_dirs(b)]
    for side, ss in (("A", sa), ("B", sb)):
        bad = [s["run"] for s in ss if not s.get("valid", True)]
        for r in bad:
            print(f"DROPPED side {side}: {r} (short window, see its summary)")
    sa = [s for s in sa if s.get("valid", True)]
    sb = [s for s in sb if s.get("valid", True)]
    if not sa or not sb:
        sys.exit("compare: each side needs at least one run directory with pacing.log")
    ra, rb = set_report(sa), set_report(sb)
    print(f"A = {a} ({len(sa)} runs)\nB = {b} ({len(sb)} runs)")
    for side, ss in (("A", sa), ("B", sb)):
        conf = {(s["sample_source"], s["refresh_hz"], s["cap_fps"]) for s in ss}
        if len(conf) > 1:
            print(f"WARNING side {side} mixes configurations {sorted(conf)}")
    ca = (sa[0]["sample_source"], sa[0]["refresh_hz"], sa[0]["cap_fps"], sa[0]["config"])
    cb = (sb[0]["sample_source"], sb[0]["refresh_hz"], sb[0]["cap_fps"], sb[0]["config"])
    if ca[:3] != cb[:3]:
        print(f"WARNING the sides differ in source/refresh/cap: {ca[:3]} vs {cb[:3]}")
    if ca[3] != cb[3]:
        print("NOTE the startup configuration lines differ between the first runs:")
        for line in sorted(set(ca[3]) ^ set(cb[3])):
            print(f"     {'A' if line in ca[3] else 'B'}: {line}")
    if len(sa) < 3 or len(sb) < 3:
        print("NOTE fewer than 3 runs a side: a difference here is not yet a measurement")
    print(f"{'':12} {'A median':>10} {'B median':>10} {'B-A':>9}   runs A | runs B")
    for key, name, fmt in SET_FIELDS:
        ma, va = ra[key]
        mb, vb = rb[key]
        print(f"{name:12} {fmt.format(ma):>10} {fmt.format(mb):>10} "
              f"{fmt.format(mb - ma):>9}   "
              f"{' '.join(fmt.format(v) for v in va)} | {' '.join(fmt.format(v) for v in vb)}")


# --------------------------------------------------------------------------- main


def parse_env(pairs):
    env = {}
    for p in pairs or []:
        if "=" not in p:
            sys.exit(f"--env wants KEY=VALUE, got {p!r}")
        k, v = p.split("=", 1)
        env[k] = v
    return env


def main():
    argv = sys.argv[1:]
    if argv and argv[0] in ("analyze", "compare"):
        cmd, rest = argv[0], argv[1:]
        if cmd == "analyze":
            if not rest:
                sys.exit("analyze RUN_DIR [RUN_DIR ...]")
            for d in rest:
                for r in run_dirs(d):
                    analyze_run(r)
        else:
            if len(rest) != 2:
                sys.exit("compare SET_A SET_B")
            compare(rest[0], rest[1])
        return
    if argv and argv[0] == "run":
        argv = argv[1:]

    ap = argparse.ArgumentParser(description="Title-screen frame pacing benchmark "
                                             "(see the module docstring).")
    ap.add_argument("--seconds", type=float, default=60, help="scored window (default 60)")
    ap.add_argument("--warmup", type=float, default=5,
                    help="seconds skipped after the title appears (default 5)")
    ap.add_argument("--runs", type=int, default=1, help="repeat the run N times")
    ap.add_argument("--label", default="", help="a name for this set, e.g. pin0")
    ap.add_argument("--exe", default=str(default_exe()), help="the cz_runtime to run")
    ap.add_argument("--settings", default="",
                    help="a settings file to use instead of your cz_settings.txt")
    ap.add_argument("--env", action="append", metavar="K=V",
                    help="an extra environment variable for the game (repeatable)")
    ap.add_argument("--boot-timeout", type=float, default=300,
                    help="seconds to wait for the title (default 300)")
    ap.add_argument("--out", default="",
                    help="set directory (default ~/DR2CZ-troubleshooting/title-bench/...)")
    args = ap.parse_args(argv)

    if not Path(args.exe).exists():
        sys.exit(f"no executable at {args.exe} (build it, or pass --exe)")
    extra = parse_env(args.env)
    if args.out:
        out = Path(args.out)
    else:
        stamp = time.strftime("%Y%m%d-%H%M%S")
        out = (Path.home() / "DR2CZ-troubleshooting" / "title-bench" /
               (stamp + (f"-{args.label}" if args.label else "")))
    out.mkdir(parents=True, exist_ok=True)
    print(f"[bench] set {out}: {args.runs} run(s). Leave the machine alone until it ends.")

    summaries = []
    for i in range(1, args.runs + 1):
        try:
            summaries.append(run_once(args, out / f"run{i}", extra))
        except RuntimeError as e:
            print(f"[bench] run{i} FAILED: {e}")
    if len(summaries) > 1:
        print(f"\n== set {out.name}: median across {len(summaries)} runs (each run's value)")
        for key, name, fmt in SET_FIELDS:
            med, vals = set_report(summaries)[key]
            print(f"   {name:12} {fmt.format(med):>9}   {' '.join(fmt.format(v) for v in vals)}")
    if len(summaries) < args.runs:
        sys.exit(1)


if __name__ == "__main__":
    main()
