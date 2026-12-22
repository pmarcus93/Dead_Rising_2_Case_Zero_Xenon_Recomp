#!/usr/bin/env python3
"""Crowd-route speed benchmark for macOS, Windows and Linux: replay the route, score the crowd.

WHY THIS EXISTS. The crowd route (config/part80_crowd_route.seq) is this port's throughput
load, and its runner, tools/part80_crowdroute.sh, only works on the machine it was written
on: it needs GNU `timeout`, a 3440x1440 pin and a private shader folder. This is the same
route from one Python file, for "is it faster". tools/title_bench.py stays the tool for "is
the frame line flat" (gotcha 222: the title is about a quarter of the crowd's draws).

TWO WAYS TO COMPARE, and the first is much stronger:

  tile-once   One run that ALTERNATES the two methods every N frames (CZ_PM4_TILE_ONCE=N,
              docs/tile-once.md). Each draw-once block is compared with the mean of the
              per-tile blocks on either side of it, so drift along the route, the random
              zombie spawns and the machine's temperature cancel. One run is a measurement.
  run         Plain runs of one configuration, scored over the stationary soak at the end of
              the route. Two sets go through `compare`. The spawns make every run land in a
              slightly different place, so alternate the arms and use 3 runs a side.

HOW A BLOCK'S ARM IS KNOWN. The runtime draws once in the even blocks of N swaps and per tile
in the odd ones, and that parity is what this script uses. It then CHECKS it: a draw-once
block has to issue well under its neighbours' draws (about 57% at the crowd), and a run where
that is not so is refused rather than averaged into a false "no difference". The first and
last 12 frames of every block are dropped, because a frame is presented a few swaps after the
walk that produced it.

THE SETTINGS ARE YOURS, WITH FOUR CHANGES. The script copies your cz_settings.txt into the
run directory and sets vsync=0 and fps_cap=0 (a capped run measures the cap), display_mode=0
(windowed: a borderless window that loses focus is minimised and stops presenting) and
skip_intro_logos=1 (the route's timing was checked with it). Resolution, MSAA, MetalFX,
shadows and detail stay as you play. `--set key=value` changes any of them for the run; your
own file is never written. The F6 graph is shown.

UNCAPPED MEANS FULL POWER. Plug a laptop in. The summary records the power source and power
mode, because both have produced a false regression here: a Windows 11 power mode switched to
"Best power efficiency" once cost a day of bisecting. It also records the load average, since
a frame time from a busy machine is not admissible.

Leave the machine alone during a run (about 3 minutes). The route is scripted and the real
mouse and keyboard are ignored, but anything else you do competes with the game. The route
has to reach a crowd of 7,000+ draws to count, and a run that does not is refused.

Usage:
  python3 tools/crowd_bench.py tile-once [--block 120] [--set K=V ...] [--label L]
  python3 tools/crowd_bench.py run [--runs 3] [--env K=V ...] [--set K=V ...] [--label L]
  python3 tools/crowd_bench.py compare SET_A SET_B
  python3 tools/crowd_bench.py analyze RUN_DIR [RUN_DIR ...]
Output goes to ~/DR2CZ-troubleshooting/crowd-bench/<time>[-label]/run<N>/ by default.
"""

import argparse
import json
import os
import platform
import re
import statistics
import subprocess
import sys
import time
from pathlib import Path

from title_bench import (REPO, config_lines, default_exe, git_describe, parse_env,
                         percentile, stop)

ROUTE = REPO / "config" / "part80_crowd_route.seq"
FIRST_PRESS = b"synthetic START DOWN"
OVERRIDES = {"vsync": "0", "fps_cap": "0", "display_mode": "0", "skip_intro_logos": "1"}
EDGE = 12        # frames dropped at each end of an alternating block
SETTLE_S = 3     # seconds of the soak skipped after the last camera move
MIN_DRAWS = 7000
HITCH_MS = 100   # a frame this long moves a block's mean by itself, so it is reported


# --------------------------------------------------------------------------- the machine


def user_settings_file():
    """cz_settings.txt where runtime/host/host_paths.cpp SavedGames() puts it."""
    name = "Dead Rising 2 Case Zero"
    home = Path.home()
    if os.name == "nt":
        base = Path(os.environ.get("USERPROFILE", home)) / "Saved Games"
    elif sys.platform == "darwin":
        base = home / "Library" / "Application Support"
    else:
        base = Path(os.environ.get("XDG_DATA_HOME") or home / ".local" / "share")
    return base / name / "cz_settings.txt"


def command_output(*cmd):
    try:
        # errors="replace": tasklist answers in the console's code page and the system's
        # language, and only the ASCII parts are looked at.
        return subprocess.run(cmd, capture_output=True, text=True, errors="replace",
                              timeout=10).stdout or ""
    except (OSError, subprocess.SubprocessError):
        return ""


def game_running():
    """Match the process NAME, never the command line: `pgrep -f` also matches the shell
    that is waiting for it."""
    if os.name == "nt":
        return "cz_runtime" in command_output("tasklist", "/FI", "IMAGENAME eq cz_runtime.exe")
    return bool(command_output("pgrep", "-x", "cz_runtime").strip())


def machine_state():
    """(facts, warnings): power source, power mode and load, each only where the OS says."""
    facts, warnings = {}, []
    if sys.platform == "darwin":
        m = re.search(r"drawing from '([^']+)'", command_output("pmset", "-g", "batt"))
        if m:
            facts["power"] = m[1]
        # `lowpowermode 0/1`, or `powermode 0/1/2` on a Mac that also has High Power Mode.
        m = re.search(r"\b(?:low)?powermode\s+(\d)", command_output("pmset", "-g"))
        if m:
            facts["power_mode"] = {"0": "Automatic", "1": "Low Power",
                                   "2": "High Power"}.get(m[1], m[1])
    elif os.name == "nt":
        import ctypes
        status = (ctypes.c_ubyte * 12)()   # SYSTEM_POWER_STATUS; byte 0 is ACLineStatus
        if ctypes.windll.kernel32.GetSystemPowerStatus(status) and status[0] < 2:
            facts["power"] = "AC Power" if status[0] else "Battery Power"
        guid = (ctypes.c_ubyte * 16)()
        try:
            if ctypes.windll.powrprof.PowerGetEffectiveOverlayScheme(guid) == 0:
                import uuid
                g = str(uuid.UUID(bytes_le=bytes(guid)))
                facts["power_mode"] = {
                    "961cc777-2547-4f9d-8174-7d86181b8a7a": "Best power efficiency",
                    "00000000-0000-0000-0000-000000000000": "Balanced",
                    "ded574b5-45a0-4f42-8737-46345c09c238": "Best performance"}.get(g, g)
        except (AttributeError, OSError):
            pass
    if hasattr(os, "getloadavg"):
        facts["load_1min"] = round(os.getloadavg()[0], 2)
        if facts["load_1min"] > (os.cpu_count() or 4) / 4:
            warnings.append(f"the machine is busy (load average {facts['load_1min']}): close "
                            f"what is running, a frame time taken now is not admissible")
    if facts.get("power", "AC Power") != "AC Power":
        warnings.append(f"running on {facts['power']}: plug in, or this measures the "
                        f"battery's power limit")
    if facts.get("power_mode") in ("Low Power", "Best power efficiency"):
        warnings.append("the system's low-power mode is on: this measures that mode")
    return facts, warnings


# --------------------------------------------------------------------------- running


def bench_settings(run_dir, extra):
    """The user's settings with OVERRIDES and --set applied, written into the run directory."""
    want = dict(OVERRIDES)
    want.update(extra)
    src = user_settings_file()
    lines = src.read_text(errors="replace").splitlines() if src.exists() else []
    out, seen = [], set()
    for line in lines:
        key = line.split("=", 1)[0]
        if key in want and not line.startswith("#"):
            line = f"{key}={want[key]}"
            seen.add(key)
        out.append(line)
    out += [f"{k}={v}" for k, v in want.items() if k not in seen]
    dst = run_dir / "settings.txt"
    dst.write_text("\n".join(out) + "\n")
    return dst


def route(soak_s):
    """(sequence, seconds from the first press to the end of the soak)."""
    seq = [l for l in ROUTE.read_text(errors="replace").splitlines()
           if l.startswith("CZ_FAKE_PRESS_SEQ=")][-1].split("=", 1)[1]
    lead_in = int(re.match(r"NONE@(\d+),", seq)[1])
    seq += f",NONE@{int(soak_s * 1000)},NONE"
    return seq, (sum(int(m) for m in re.findall(r"@(\d+)", seq)) - lead_in) / 1000.0


def run_once(args, run_dir, extra_env):
    run_dir.mkdir(parents=True, exist_ok=True)
    log_path = run_dir / "run.log"
    seq, length_s = route(args.soak)
    facts, warnings = machine_state()
    for w in warnings:
        print(f"[bench] WARNING {w}")

    env = dict(os.environ)
    # A variable left over in the shell reaches the game as surely as --env does, so it is
    # recorded and printed the same way: a forgotten CZ_PM4_TILE_ONCE=0 is the wrong baseline.
    shown = {k: v for k, v in env.items() if k.startswith("CZ_")}
    if shown:
        warnings.append("set in this shell and passed to the game: " + ", ".join(sorted(shown)))
        print(f"[bench] WARNING {warnings[-1]}")
    shown.update(extra_env)
    env.update({
        "CZ_VKDRAW": "1", "CZ_PACING_GRAPH": "1", "CZ_BUG_REPORTS": "0",
        "CZ_DEBUG_MENU": "1", "CZ_FAKE_START_MS": "100", "CZ_FAKE_PRESS_SEQ": seq,
        # The real mouse and keyboard are shut out. The scripted pad already replaces the
        # ordinary input path, but the native mouse camera is a second one: a mouse moved
        # during a run turned the camera off the crowd (3,000 draws, not 8,000).
        "CZ_NO_NATIVE_KBM": "1",
        # The route's own flags: nobody dies, and nothing pushes the player off the spot.
        "CZ_DEBUG_FLAGS": "CHUCK GOD MODE,DISABLE DEATH SEQUENCE,ZOMBIES IGNORE ALL HUMANS",
        "CZ_SETTINGS_FILE": str(bench_settings(run_dir, args.set)),
        "CZ_VK_FRAME_TRACE": str(run_dir / "frames.tsv"),
    })
    if args.cmd == "tile-once":
        env["CZ_PM4_TILE_ONCE"] = str(args.block)
    env.update(extra_env)

    exe = Path(args.exe).resolve()
    print(f"[bench] {run_dir.name}: starting {exe}")
    with open(log_path, "wb") as log:
        proc = subprocess.Popen([str(exe)], cwd=str(exe.parent), env=env,
                                stdout=log, stderr=subprocess.STDOUT)
        try:
            # The route's clock starts at the title's first input poll, which boot time
            # moves about. Its first press is in the log, so everything is timed from that.
            t_start, t_press, pos, tail = time.monotonic(), None, 0, b""
            while t_press is None:
                if proc.poll() is not None:
                    raise RuntimeError(f"the game exited (code {proc.returncode}) before the "
                                       f"route began; see {log_path}")
                if time.monotonic() - t_start > args.boot_timeout:
                    raise RuntimeError(f"the route did not begin within {args.boot_timeout} s "
                                       f"(a first run builds the shader cache: raise "
                                       f"--boot-timeout); see {log_path}")
                time.sleep(0.1)
                with open(log_path, "rb") as f:
                    f.seek(pos)
                    chunk = f.read()
                pos += len(chunk)
                if FIRST_PRESS in tail + chunk:
                    t_press = time.monotonic()
                tail = (tail + chunk)[-len(FIRST_PRESS):]
            print(f"[bench] {run_dir.name}: route began after {t_press - t_start:.0f} s, "
                  f"{length_s:.0f} s to go. Leave the machine alone.")
            while time.monotonic() < t_press + length_s:
                if proc.poll() is not None:
                    raise RuntimeError(f"the game exited (code {proc.returncode}) during the "
                                       f"route; see {log_path}")
                time.sleep(0.25)
        finally:
            stop(proc)

    meta = {"label": args.label, "mode": args.cmd, "exe": str(exe), "source": git_describe(),
            "host": platform.platform(), "machine": facts, "warnings": warnings,
            "block": args.block if args.cmd == "tile-once" else 0, "soak_s": args.soak,
            "env": shown, "set": args.set, "when": time.strftime("%Y-%m-%d %H:%M:%S")}
    (run_dir / "meta.json").write_text(json.dumps(meta, indent=2))
    return analyze_run(run_dir)


# --------------------------------------------------------------------------- analysis


def read_trace(path):
    """One dict per presented frame, times in ms. A row cut short by the stop is dropped."""
    rows, cols = [], None
    with open(path, errors="replace") as f:
        for line in f:
            p = line.split()
            if not p or p[0] == "#":
                continue
            if cols is None:
                cols = p
            elif len(p) == len(cols):
                r = dict(zip(cols, p))
                rows.append({"frame": int(r["frame"]), "draws": int(r["draws"]),
                             "wall": int(r["wallUs"]) / 1000, "walk": int(r["walkUs"]) / 1000,
                             "gpu": int(r["gpuUs"]) / 1000, "fence": int(r["fenceUs"]) / 1000})
    return rows


def score(rows):
    wall = sorted(r["wall"] for r in rows)
    return {"mean": statistics.fmean(wall), "median": statistics.median(wall),
            "p99": percentile(wall, 99),
            "walk": statistics.fmean(r["walk"] for r in rows),
            "gpu": statistics.fmean(r["gpu"] for r in rows),
            "fence": statistics.fmean(r["fence"] for r in rows),
            "draws": statistics.median(r["draws"] for r in rows)}


FIELDS = [("mean", "frame, mean"), ("median", "frame, median"), ("p99", "frame, p99"),
          ("walk", "packet walk"), ("gpu", "GPU"), ("fence", "wait for GPU")]


def tile_once_pairs(rows, n):
    """([(per-tile neighbours' mean score, draw-once score)], one per usable even block;
    the frame times those blocks hold, {"tiled": [...], "once": [...]})."""
    blocks = {}
    for r in rows:
        if EDGE <= r["frame"] % n < n - EDGE and 0 < r["wall"] < 1000:
            blocks.setdefault(r["frame"] // n, []).append(r)
    scored = {b: score(v) for b, v in blocks.items() if len(v) >= n // 2}
    pairs, used = [], set()
    for b in sorted(scored):
        if b % 2 or b - 1 not in scored or b + 1 not in scored:
            continue
        before, once, after = scored[b - 1], scored[b], scored[b + 1]
        if min(before["draws"], after["draws"]) >= MIN_DRAWS:
            pairs.append(({k: (before[k] + after[k]) / 2 for k in once}, once))
            used |= {b - 1, b, b + 1}
    walls = {arm: sorted(r["wall"] for b in used if b % 2 == odd for r in blocks[b])
             for arm, odd in (("tiled", 1), ("once", 0))}
    return pairs, walls


def analyze_tile_once(rows, n, log_text, warnings):
    pairs, walls = tile_once_pairs(rows, n)
    if len(pairs) < 5:
        raise RuntimeError(f"only {len(pairs)} block pairs reached a {MIN_DRAWS}-draw crowd "
                           f"(5 needed): the route missed it, or the detail settings are low")
    split = [o for t, o in pairs if o["draws"] < 0.8 * t["draws"]]
    if len(split) < len(pairs):
        raise RuntimeError(f"the arms are not separated: only {len(split)} of {len(pairs)} "
                           f"draw-once blocks issued fewer draws than their neighbours. Is "
                           f"this binary built from a branch with CZ_PM4_TILE_ONCE?")
    if re.search(r"tile-once: .*UNEXPECTED", log_text):
        warnings.append("a scene did not have the expected shape and draw-once switched "
                        "itself off: grep UNEXPECTED in run.log")
    hitches = {arm: sum(w > HITCH_MS for w in v) for arm, v in walls.items()}
    if any(hitches.values()):
        warnings.append(f"frames over {HITCH_MS} ms: {hitches['tiled']} per tile, "
                        f"{hitches['once']} once. They distort the mean: read the median, and "
                        f"run again with nothing else open")
    if len(pairs) < 10:
        warnings.append(f"only {len(pairs)} block pairs: repeat the run before quoting it")
    out = {"pairs": len(pairs), "hitches": hitches}
    for key, _ in FIELDS + [("draws", "")]:
        change = [o[key] - t[key] for t, o in pairs]
        out[key] = {"tiled": statistics.fmean(t[key] for t, _ in pairs),
                    "once": statistics.fmean(o[key] for _, o in pairs),
                    "change": statistics.fmean(change), "low": min(change),
                    "high": max(change), "faster": sum(c < 0 for c in change)}
    # p99 over all of an arm's frames: one block has too few for a 99th percentile.
    t, o = (percentile(walls[arm], 99) for arm in ("tiled", "once"))
    out["p99"] = {"tiled": t, "once": o, "change": o - t}
    return out


def analyze_run(run_dir):
    run_dir = Path(run_dir)
    meta = json.loads((run_dir / "meta.json").read_text())
    rows = read_trace(run_dir / "frames.tsv")
    if not rows:
        raise RuntimeError(f"{run_dir}: the frame trace is empty; see run.log")
    log_text = (run_dir / "run.log").read_text(errors="replace")
    warnings = list(meta["warnings"])
    s = {"run": str(run_dir), "mode": meta["mode"], "config": config_lines(run_dir / "run.log")}

    lines = [f"== {run_dir.name}" + (f"  [{meta['label']}]" if meta["label"] else "") +
             f"  source {meta['source']}",
             "   machine: " + ", ".join(f"{k} {v}" for k, v in meta["machine"].items())]
    if meta["env"]:
        lines.append("   env: " + " ".join(f"{k}={v}" for k, v in meta["env"].items()))
    lines += ["   " + c for c in s["config"]]

    if meta["mode"] == "tile-once":
        s["result"] = r = analyze_tile_once(rows, meta["block"], log_text, warnings)
        lines.append(f"   {r['pairs']} block pairs of {meta['block']} frames at the crowd, "
                     f"draws {r['draws']['tiled']:.0f} -> {r['draws']['once']:.0f}")
        lines.append(f"   {'ms':14} {'per tile':>9} {'once':>9} {'change':>9}   "
                     f"every block          lower in")
        for key, name in FIELDS:
            v = r[key]
            spread = (f"   {v['low']:+6.2f} to {v['high']:+6.2f}     "
                      f"{v['faster']} of {r['pairs']}" if "low" in v else "   (all frames)")
            lines.append(f"   {name:14} {v['tiled']:9.2f} {v['once']:9.2f} "
                         f"{v['change']:+9.2f}{spread}")
        lines.append(f"   fps from the median: {1000 / r['median']['tiled']:.1f} -> "
                     f"{1000 / r['median']['once']:.1f}")
    else:
        # The soak, counted back from the end of the trace: the run is stopped at its end.
        need = max(5.0, meta["soak_s"] - SETTLE_S) * 1000
        t, k = 0.0, len(rows)
        while k and t < need:
            k -= 1
            t += rows[k]["wall"]
        s["result"] = r = score(rows[k:])
        r["frames"], r["fps"] = len(rows) - k, 1000 / r["mean"]
        # Draw-once issues about 57% of the draws for the same crowd, so only a run that has
        # it on may pass with fewer. For any other run that would be a quiet street.
        # It has been the default since 2026-12-21, so the variable cannot say; the log does,
        # for older binaries too.
        once = "drawn once, at full width" in log_text
        need_draws = MIN_DRAWS * (0.55 if once else 1)
        if r["draws"] < need_draws:
            warnings.append(f"INVALID: the soak has a median of {r['draws']:.0f} draws "
                            f"({need_draws:.0f} needed), so the route missed the crowd (or the "
                            f"detail settings are low)")
            r["invalid"] = True
        lines.append(f"   soak: {r['frames']} frames, median {r['draws']:.0f} draws, "
                     f"{r['fps']:.1f} fps")
        lines.append("   ms: " + ", ".join(f"{name} {r[key]:.2f}" for key, name in FIELDS))
    lines += [f"   WARNING {w}" for w in warnings]
    s["warnings"] = warnings
    (run_dir / "summary.json").write_text(json.dumps(s, indent=2))
    text = "\n".join(lines)
    (run_dir / "summary.txt").write_text(text + "\n")
    print(text)
    return s


def run_dirs(path):
    path = Path(path)
    if (path / "frames.tsv").exists():
        return [path]
    return sorted(p.parent for p in path.glob("*/frames.tsv"))


def compare(a, b):
    sides = []
    for name, path in (("A", a), ("B", b)):
        runs = [json.loads((d / "summary.json").read_text()) for d in run_dirs(path)
                if (d / "summary.json").exists()]
        if any(r["mode"] != "run" for r in runs):
            sys.exit("compare is for sets made by `run`; a tile-once run holds both arms")
        good = [r for r in runs if not r["result"].get("invalid")]
        if not good:
            sys.exit(f"side {name}: no valid run in {path}")
        print(f"{name} = {path} ({len(good)} runs" +
              (f", {len(runs) - len(good)} dropped)" if len(good) < len(runs) else ")"))
        sides.append(good)
    if min(map(len, sides)) < 3:
        print("NOTE fewer than 3 runs a side: a difference here is not yet a measurement")
    print(f"{'':14} {'A median':>9} {'B median':>9} {'B-A':>8}   runs A | runs B")
    for key, name in FIELDS + [("draws", "draws")]:
        va, vb = ([r["result"][key] for r in side] for side in sides)
        fmt = "{:.0f}" if key == "draws" else "{:.2f}"
        ma, mb = statistics.median(va), statistics.median(vb)
        print(f"{name:14} {fmt.format(ma):>9} {fmt.format(mb):>9} {fmt.format(mb - ma):>8}   "
              f"{' '.join(map(fmt.format, va))} | {' '.join(map(fmt.format, vb))}")


# --------------------------------------------------------------------------- main


def main():
    ap = argparse.ArgumentParser(description="Crowd-route speed benchmark (see the module "
                                             "docstring).")
    sub = ap.add_subparsers(dest="cmd", required=True)
    for cmd, text in (("tile-once", "one run that alternates draw-once with per-tile"),
                      ("run", "plain runs of one configuration, for `compare`")):
        p = sub.add_parser(cmd, help=text)
        p.add_argument("--runs", type=int, default=1, help="repeat N times (default 1)")
        p.add_argument("--soak", type=float, default=60,
                       help="seconds standing in the crowd at the end (default 60)")
        p.add_argument("--label", default="", help="a name for this set")
        p.add_argument("--exe", default=str(default_exe()), help="the cz_runtime to run")
        p.add_argument("--set", action="append", metavar="K=V",
                       help="a cz_settings.txt value for this run only (repeatable)")
        p.add_argument("--env", action="append", metavar="K=V",
                       help="an extra environment variable for the game (repeatable)")
        p.add_argument("--boot-timeout", type=float, default=300,
                       help="seconds to wait for the route to begin (default 300)")
        p.add_argument("--out", default="", help="set directory")
        p.add_argument("--block", type=int, default=120,
                       help=argparse.SUPPRESS if cmd == "run" else
                       "frames per block (default 120)")
    p = sub.add_parser("compare", help="two sets made by `run`, side by side")
    p.add_argument("a")
    p.add_argument("b")
    p = sub.add_parser("analyze", help="re-score saved runs")
    p.add_argument("dirs", nargs="+")
    args = ap.parse_args()

    if args.cmd == "compare":
        return compare(args.a, args.b)
    if args.cmd == "analyze":
        for r in [r for d in args.dirs for r in run_dirs(d)]:
            try:
                analyze_run(r)
            except RuntimeError as e:
                sys.exit(f"{r}: {e}")
        return

    args.set, extra = parse_env(args.set), parse_env(args.env)
    if args.cmd == "tile-once" and args.block < 4 * EDGE:
        sys.exit(f"--block must be at least {4 * EDGE}")
    if not Path(args.exe).exists():
        sys.exit(f"no executable at {args.exe} (build it, or pass --exe)")
    if game_running():
        sys.exit("the game is already running: close it first, two copies share a GPU")
    out = Path(args.out) if args.out else (
        Path.home() / "DR2CZ-troubleshooting" / "crowd-bench" /
        (time.strftime("%Y%m%d-%H%M%S") + (f"-{args.label}" if args.label else "")))
    out.mkdir(parents=True, exist_ok=True)
    print(f"[bench] {out}: {args.runs} run(s) of about "
          f"{(route(args.soak)[1] + 30) / 60:.0f} minutes each")
    failed = 0
    for i in range(1, args.runs + 1):
        try:
            s = run_once(args, out / f"run{i}", extra)
            failed += bool(s["result"].get("invalid"))
        except RuntimeError as e:
            failed += 1
            print(f"[bench] run{i} FAILED: {e}")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
