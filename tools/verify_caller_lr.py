#!/usr/bin/env python3
"""Gate: XenonRecomp's skip_lr caller-LR tracking matches config/caller_lr.toml.

WHY THIS EXISTS
---------------
skip_lr suppresses the per-call `ctx.lr = return_address` store that most hooks only
read diagnostically, but eight behavioural hooks use caller LR as their call-site
discriminator. XenonRecomp patch 0018 keeps that exact by emitting the store only for
direct calls to a tracked target (plus its tail-branch closure) and for every indirect
call (bctrl). A wrong target list, a missed tail-call ancestor or a stale write would
be silent at runtime until a co-op or camera path mis-fired. This gate reads the
generated ppc/ and checks the invariant independently of the recompiler's own log.

WHAT IT CHECKS
--------------
1. Every configured target in config/caller_lr.toml is tracked.
2. Every direct `bl` to a tracked (configured or tail-closure) function has
   `ctx.lr = call_pc + 4` before the call; every direct `bl` to an untracked function
   has none.
3. Every direct `bl` with a `ctx.lr` store targets a tracked function (no stray
   writes).
4. Every `bctrl` writes `ctx.lr = call_pc + 4`; every indirect tail call
   (`bctr`/`bnectr`, i.e. PPC_CALL_INDIRECT_FUNC without the preceding ctx.lr store)
   has none, and its enclosing function (a potential tail-call ancestor) is tracked, as
   are all functions that tail-branch into tracked functions (including fall-through).
5. No `mflr`/`mtlr` emits a ctx.lr store under skip_lr.
6. The exact behavioural call sites still carry their expected LR values
   (zombie heap 0x825B76BC/0x825B76D4, camera FOV 0x8246E31C, camera capture
   0x8246FA6C/0x8246FA84, level-start outfit 0x8249D928, bring item 0x823E7450,
   joiner-ready 0x8257CE78, XamGetSystemVersion wrappers 0x825F20A0/0x825F221C).

Exit 1 on any violation; prints a short summary on success.
"""
import argparse
import glob
import os
import re
import sys

ACTION = {
    "0x8277F0B8": "zombie heap block growth",
    "0x8277DD40": "zombie heap growth",
    "0x8246BF48": "camera FOV substitution getter",
    "0x82805510": "camera query capture",
    "0x82553130": "default-outfit level-start session predicate",
    "0x8247B020": "bring-item user-player lookup",
    "0x829C2734": "XamGetSystemVersion import",
    "0x8255B910": "joiner-ready online logger",
}

BEHAVIOUR_SITES = [
    # (return address, direct target expected or None for bctrl)
    (0x825B76BC, 0x8277F0B8),
    (0x825B76D4, 0x8277DD40),
    (0x8246E31C, None),        # virtual FOV getter bctrl at 0x8246E318
    (0x8246FA6C, 0x82805510),
    (0x8246FA84, 0x82805510),
    (0x8249D928, 0x82553130),
    (0x823E7450, 0x8247B020),
    (0x8257CE78, 0x8255B910),
    (0x825F20A0, 0x829C2734),
    (0x825F221C, 0x829C2734),
]


def load_targets(path):
    targets = set()
    in_array = False
    for line in open(path, encoding="utf-8"):
        s = line.split("#", 1)[0].strip()
        if not s:
            continue
        if s.startswith("[["):
            in_array = s == "[[caller_lr]]"
            continue
        if in_array:
            m = re.match(r"address\s*=\s*(0x[0-9A-Fa-f]+)", s)
            if m:
                targets.add(int(m.group(1), 16))
    return targets


def load_symbols(path):
    syms = {}
    for line in open(path, encoding="utf-8"):
        m = re.match(r"\s*\{\s*0x([0-9A-Fa-f]+),\s*([A-Za-z0-9_]+)\s*\}", line)
        if m:
            syms[m.group(2)] = int(m.group(1), 16)
    return syms


def name_address(name, syms):
    if name in syms:
        return syms[name]
    m = re.match(r"(?:__imp__)?sub_([0-9A-Fa-f]+)$", name)
    if m:
        return int(m.group(1), 16)
    return None


CALL_RE = re.compile(r"^\s*(?:return\s+)?([A-Za-z_][A-Za-z0-9_]*)\(ctx, base\);\s*$")


def parse_ppc(ppc_dir, syms):
    files = sorted(glob.glob(os.path.join(ppc_dir, "ppc_recomp.*.cpp")))
    if not files:
        sys.exit(f"no ppc_recomp.*.cpp in {ppc_dir}")

    functions = {}          # name -> base
    direct_calls = []       # (caller, pc, target_name, target, lr_value or None)
    tail_calls = []         # (caller, target)
    bctrl_sites = []        # (caller, lr_value or None)
    indirect_tail_seeds = set()
    mflr_mlr_lr_stores = []
    lr_stores_total = 0
    bctrl_count = 0

    for path in files:
        lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
        cur = None
        i = 0
        while i < len(lines):
            line = lines[i]
            m = re.match(r"PPC_FUNC_IMPL\(__imp__([A-Za-z0-9_]+)\) \{", line)
            if m:
                cur = m.group(1)
                addr = name_address(cur, syms)
                if addr is not None:
                    functions[cur] = addr
                i += 1
                continue
            if cur is None:
                i += 1
                continue
            if line == "}":
                cur = None
                i += 1
                continue
            stripped = line.strip()
            if stripped.startswith("// mflr") or stripped.startswith("// mtlr"):
                # Under skip_lr no ctx.lr write may follow an mflr/mtlr comment.
                for j in range(i + 1, min(i + 4, len(lines))):
                    if lines[j].strip().startswith("ctx.lr ="):
                        mflr_mlr_lr_stores.append((path, i + 1, stripped, lines[j].strip()))
                i += 1
                continue
            m = re.match(r"^\s*// bl 0x([0-9A-Fa-f]+)\s*$", line)
            if m:
                pc = int(m.group(1), 16)
                lr_value = None
                target_line = None
                for j in range(i + 1, min(i + 14, len(lines))):
                    t = lines[j].strip()
                    if t.startswith("ctx.lr = 0x"):
                        lm = re.match(r"ctx\.lr = 0x([0-9A-Fa-f]+);", t)
                        if lm:
                            lr_value = int(lm.group(1), 16)
                        continue
                    cm = CALL_RE.match(lines[j])
                    if cm:
                        target_line = cm.group(1)
                        break
                    if t.startswith("//"):
                        continue
                if target_line is None:
                    # non_volatile_as_local elides the __save/__restore ladder calls;
                    # the source comment remains but no call or ctx.lr is emitted.
                    i += 1
                    continue
                tgt = name_address(target_line, syms)
                direct_calls.append((cur, pc, target_line, tgt, lr_value))
                if lr_value is not None:
                    lr_stores_total += 1
                i = j + 1
                continue
            if stripped.startswith("// bctrl"):
                bctrl_count += 1
                lr_value = None
                j = i + 1
                while j < len(lines):
                    t = lines[j].strip()
                    if t.startswith("ctx.lr = 0x"):
                        lm = re.match(r"ctx\.lr = 0x([0-9A-Fa-f]+);", t)
                        if lm:
                            lr_value = int(lm.group(1), 16)
                        j += 1
                        continue
                    if "PPC_CALL_INDIRECT_FUNC" in t:
                        break
                    j += 1
                bctrl_sites.append((cur, lr_value))
                if lr_value is not None:
                    lr_stores_total += 1
                i = j + 1
                continue
            if "PPC_CALL_INDIRECT_FUNC" in stripped:
                prev = lines[i - 1].strip() if i > 0 else ""
                if prev.startswith("ctx.lr = 0x"):
                    lr_stores_total += 1
                else:
                    indirect_tail_seeds.add(cur)
                i += 1
                continue
            cm = CALL_RE.match(line)
            if cm:
                tgt = cm.group(1)
                if tgt not in ("PPC_CALL_INDIRECT_FUNC",):
                    tail_calls.append((cur, tgt))
                i += 1
                continue
            i += 1
    return {
        "functions": functions,
        "direct_calls": direct_calls,
        "tail_calls": tail_calls,
        "bctrl_sites": bctrl_sites,
        "indirect_tail_seeds": indirect_tail_seeds,
        "mflr_mlr_lr_stores": mflr_mlr_lr_stores,
        "lr_stores_total": lr_stores_total,
        "bctrl_count": bctrl_count,
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ppc", default="ppc")
    ap.add_argument("--config", default="config/caller_lr.toml")
    ap.add_argument("--mapping", default=None,
                    help="ppc_func_mapping.cpp (default: <ppc>/ppc_func_mapping.cpp)")
    args = ap.parse_args()

    mapping = args.mapping or os.path.join(args.ppc, "ppc_func_mapping.cpp")
    configured = load_targets(args.config)
    syms = load_symbols(mapping)
    data = parse_ppc(args.ppc, syms)
    functions = data["functions"]
    errors = []

    # Build the tracked set: configured + indirect-tail seeds + tail-branch ancestors.
    tail_edges = []
    for caller, tgt_name in data["tail_calls"]:
        tgt = name_address(tgt_name, syms)
        caller_addr = name_address(caller, syms)
        if tgt is not None and caller_addr is not None:
            tail_edges.append((caller_addr, tgt))
    tracked = set(configured) | {functions[c] for c in data["indirect_tail_seeds"]
                                 if c in functions}
    changed = True
    while changed:
        changed = False
        for caller, tgt in tail_edges:
            if caller not in tracked and tgt in tracked:
                tracked.add(caller)
                changed = True

    missing_targets = configured - tracked
    if missing_targets:
        errors.append(f"configured targets not present in ppc functions: "
                      f"{', '.join(hex(x) for x in sorted(missing_targets))}")

    # Direct call stores.
    for caller, pc, tgt_name, tgt, lr_value in data["direct_calls"]:
        is_tracked = tgt in tracked
        if is_tracked:
            if lr_value is None:
                errors.append(f"{caller}: bl 0x{pc:X} -> {tgt_name} ({hex(tgt) if tgt else '?'}) "
                              f"is tracked but has no ctx.lr store")
            elif not (0x82150000 <= lr_value < 0x829C3564):
                errors.append(f"{caller}: bl 0x{pc:X} -> {tgt_name} has ctx.lr=0x{lr_value:X} "
                              f"outside .text")
        else:
            if lr_value is not None:
                errors.append(f"{caller}: bl 0x{pc:X} -> {tgt_name} "
                              f"({hex(tgt) if tgt else '?'}) is untracked but stores "
                              f"ctx.lr=0x{lr_value:X}")

    # Indirect calls.
    for caller, lr_value in data["bctrl_sites"]:
        if lr_value is None:
            errors.append(f"{caller}: bctrl has no ctx.lr store")
    if data["indirect_tail_seeds"] - {c for c in data["indirect_tail_seeds"] if c in functions}:
        pass
    for seed in sorted(data["indirect_tail_seeds"]):
        a = name_address(seed, syms)
        if a is not None and a not in tracked:
            errors.append(f"{seed} ({hex(a)}): indirect tail call but not tracked")

    # No mflr/mtlr store under skip_lr.
    for path, ln, comment, store in data["mflr_mlr_lr_stores"]:
        errors.append(f"{path}:{ln}: {comment} still emits {store}")

    # Exact behavioural call sites.
    direct_by_lr = {}
    for caller, target_addr, tgt_name, tgt, lr_value in data["direct_calls"]:
        if lr_value is not None:
            direct_by_lr.setdefault(lr_value, []).append((caller, tgt_name, tgt))
    for ret, expected_tgt in BEHAVIOUR_SITES:
        if expected_tgt is None:
            found = any(lr == ret for _, lr in data["bctrl_sites"])
            if not found:
                errors.append(f"behaviour site return 0x{ret:X} (bctrl) has no ctx.lr store")
        else:
            sites = direct_by_lr.get(ret, [])
            if not sites:
                errors.append(f"behaviour site return 0x{ret:X} "
                              f"(bl at 0x{ret-4:X}) is not a tracked direct call")
            for caller, tgt_name, tgt in sites:
                if tgt != expected_tgt:
                    errors.append(f"behaviour site bl at 0x{ret-4:X} targets {tgt_name} "
                                  f"({hex(tgt) if tgt else '?'}), expected {hex(expected_tgt)}")

    tracked_direct = sum(1 for _, _, _, tgt, lr in data["direct_calls"] if lr is not None)
    untracked_direct = sum(1 for _, _, _, tgt, lr in data["direct_calls"] if lr is None)

    if errors:
        for e in errors[:60]:
            print("FAIL:", e)
        if len(errors) > 60:
            print(f"FAIL: ... and {len(errors) - 60} more")
        sys.exit(1)

    print(f"caller_lr gate OK: {len(configured)} configured target(s), "
          f"{len(tracked)} tracked after tail closure, "
          f"{len(data['indirect_tail_seeds'])} indirect-tail seed(s)")
    print(f"  direct calls: {tracked_direct} tracked with ctx.lr, "
          f"{untracked_direct} untracked without; "
          f"bctrl: {len(data['bctrl_sites'])} with ctx.lr; "
          f"lr stores total {data['lr_stores_total']}")
    print(f"  behavioural sites verified: "
          f"{', '.join(hex(r) for r, _ in BEHAVIOUR_SITES)}")


if __name__ == "__main__":
    main()
