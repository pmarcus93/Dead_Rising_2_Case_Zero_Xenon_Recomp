#!/usr/bin/env python3
"""Find the guest code that XenonRecomp's `*_as_local` options would silently break.

WHY THIS EXISTS
---------------
XenonRecomp can emit a guest register as a C++ local (`cr6`, `ctr`, `r31`) instead of
a field of the shared PPCContext (`ctx.cr6`). The compiler can then keep it in a host
register, which is the point: part 116 found the recompiled code's cost is this
context-struct traffic, and that PGO, ThinLTO and -O3 cannot touch it.

The locals are zero-initialised in EVERY function and are private to it. That is
correct for code that follows the PowerPC ABI and wrong, with no diagnostic, for code
that does not:

  H1  a function READS a moved register before it WRITES it, on some path from its
      entry. Under the ABI nobody does this, so each site is a function that expects
      a value its caller left in a register: a fragment of a larger function that the
      recompiler (or one of our 139 bound overrides) split off, or a helper with a
      private calling convention. Example, measured: `__savefpr_N` / `__savevmx_N`
      take their stack address in r12, so `non_argument_as_local` alone would make
      them store the non-volatiles through a stale r12. (With `non_volatile_as_local`
      the recompiler stops emitting those calls, which is why the two options belong
      together.)

  H2  a function READS a moved VOLATILE register after a call, with no write in
      between. Under the ABI a callee leaves garbage there, so nobody reads it; a hit
      is a callee that RETURNS something outside r3/f1/v2, and with locals the caller
      would read its own pre-call value instead.

  H3  (skip_msr) `mfmsr` stops being emitted at all, so its destination register is
      left unwritten. Safe only if that value is never read by anything except the
      `mtmsrd` that is also removed.

A program that compiles and boots proves none of this, because the failure is a wrong
value, not a crash. So this tool is the gate for turning an option on: exit 1 means a
real hazard for the options selected.

HOW
---
It reads the generated `ppc/ppc_recomp.*.cpp` (any configuration: it reasons about
the `ctx.X` spelling, so run it on a ppc/ generated with the options still OFF, or it
cannot see the registers that are already locals). Each function becomes a
statement-level control-flow graph (`goto`, `if (...) goto`, `if (...) { ... }`,
`switch`, `return`), and a forward may-analysis over bitsets answers H1 and H2.

What it deliberately does NOT model, and why that is safe or reported:
  * `xer.so`: every compare copies it into a CR field, so it is read in every
    function. It is checked GLOBALLY instead: if nothing in the image ever writes it,
    it is 0 in both the ctx and the local form and cannot differ. The tool prints
    the count of writers and fails if it is not zero.
  * a 32-bit write (`ctx.r11.u32 = ...`) counts as a full write. The upper half is
    the only thing that could differ, and nothing here moves a GPR in step 2.
  * calls do not define anything for H1: in local form a call cannot initialise the
    caller's local.

--self-test runs the analysis on hand-written functions with a known answer, plus
the positive control from the image itself (the r12-based ladders must be flagged
under non_argument). A check that has never fired has not been shown able to fire
(gotcha 30).

USAGE
    python3 tools/find_local_register_hazards.py                  # options enabled in config
    python3 tools/find_local_register_hazards.py --groups cr,ctr,xer,reserved,msr
    python3 tools/find_local_register_hazards.py --groups all --examples 20
    python3 tools/find_local_register_hazards.py --self-test
"""
import argparse
import glob
import os
import re
import sys
from collections import defaultdict

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# ---------------------------------------------------------------------------------
# Units: one bit each. A CR field is four units because compare/mtcr/mfocrf address
# the sub-fields separately.
# ---------------------------------------------------------------------------------
UNITS = []
for i in range(8):
    for f in ("lt", "gt", "eq", "so"):
        UNITS.append(f"cr{i}.{f}")
UNITS += ["ctr", "xer.ca", "reserved"]
UNITS += [f"r{i}" for i in range(32)]
UNITS += [f"f{i}" for i in range(32)]
UNITS += [f"v{i}" for i in range(128)]
BIT = {u: 1 << n for n, u in enumerate(UNITS)}


def mask(names):
    m = 0
    for n in names:
        m |= BIT[n]
    return m


def cr_units(i):
    return [f"cr{i}.{f}" for f in ("lt", "gt", "eq", "so")]


# The option groups, exactly as recompiler.cpp's r()/f()/v()/cr()/ctr()/xer() decide.
GROUPS = {
    "cr": mask(u for i in range(8) for u in cr_units(i)),
    "ctr": BIT["ctr"],
    "xer": BIT["xer.ca"],
    "reserved": BIT["reserved"],
    "nonarg": mask(["r0", "r2", "r11", "r12", "f0"] + [f"v{i}" for i in range(32, 64)]),
    "nonvol": mask([f"r{i}" for i in range(14, 32)] + [f"f{i}" for i in range(14, 32)]
                   + [f"v{i}" for i in range(14, 32)] + [f"v{i}" for i in range(64, 128)]),
}
CONFIG_KEYS = {"cr_as_local": "cr", "ctr_as_local": "ctr", "xer_as_local": "xer",
               "reserved_as_local": "reserved", "non_argument_as_local": "nonarg",
               "non_volatile_as_local": "nonvol", "skip_msr": "msr"}

# Volatile across a call under the Xbox 360 ABI: cr0/1/5/6/7, ctr, xer, the
# reservation, r0/r2/r11/r12 (r3-r10 are arguments and are not moved by any option),
# f0, v32-v63. cr2-4, r14-31, f14-31, v14-31 and v64-127 are preserved.
VOLATILE = (mask(u for i in (0, 1, 5, 6, 7) for u in cr_units(i))
            | BIT["ctr"] | BIT["xer.ca"] | BIT["reserved"]
            | mask(["r0", "r2", "r11", "r12", "f0"] + [f"v{i}" for i in range(32, 64)]))

REF = re.compile(r"\bctx\.(cr[0-7]|ctr|xer|reserved|r\d+|f\d+|v\d+)\b(?:\.(\w+))?")
CALL = re.compile(r"\b(?:sub_[0-9A-F]+|__imp__\w+|__save\w+|__rest\w+|PPC_CALL_INDIRECT_FUNC)\s*\(")
LABEL = re.compile(r"^(loc_[0-9A-F]+):$")
GOTO = re.compile(r"\bgoto (loc_[0-9A-F]+);")
FULL_WIDTH = {"u64", "s64", "f64"}
NONVOL_UNITS = set([f"r{i}" for i in range(14, 32)] + [f"f{i}" for i in range(14, 32)]
                   + [f"v{i}" for i in range(14, 32)] + [f"v{i}" for i in range(64, 128)])
# A STACK SAVE of a non-volatile: its whole value stored to an r1- or r12-based address
# (r12 is the frame address the __save ladders and some prologues use). Under locals a
# function saves its own zero-initialised local and later restores it into that same
# local, which is harmless, so H1 does not count it as a use. Any other read still counts.
SAVE_GF = re.compile(r"PPC_STORE_U(?:32|64)\(ctx\.r(?:1|12)\.u32 \+ -?\d+, ctx\.([rf]\d+)\.u(?:32|64)\);$")
SAVE_V = re.compile(r"simde_mm_store_si128\(\(simde__m128i\*\)\(base \+ \(\(ctx\.r\d+\.u32 \+ ctx\.r(?:1|12)\.u32\) & ~0xF\)\), "
                    r"simde_mm_shuffle_epi8\(simde_mm_load_si128\(\(simde__m128i\*\)ctx\.(v\d+)\.u8\)")


def ref_units(reg, sub):
    """The units one `ctx.<reg>[.<sub>]` reference touches."""
    if reg.startswith("cr"):
        i = int(reg[2])
        if sub in ("lt", "gt", "eq", "so"):
            return [f"cr{i}.{sub}"]
        if sub == "un":
            return [f"cr{i}.so"]
        return cr_units(i)
    if reg == "xer":
        # a bare `ctx.xer` is the compare's argument, which reads only .so
        return ["xer.ca"] if sub == "ca" else []
    if reg in ("ctr", "reserved"):
        return [reg]
    return [reg] if reg in BIT else []


def assignment_split(stmt):
    """Return (lhs, op, rhs) for a top-level assignment, else None."""
    depth = 0
    i = 0
    n = len(stmt)
    while i < n:
        c = stmt[i]
        if c in "([":
            depth += 1
        elif c in ")]":
            depth -= 1
        elif c == "=" and depth == 0:
            prev = stmt[i - 1] if i else ""
            nxt = stmt[i + 1] if i + 1 < n else ""
            if nxt == "=" or prev in "=!<>":
                i += 2 if nxt == "=" else 1
                continue
            op = "="
            lhs_end = i
            if prev in "|&+-^*/" and i >= 1:
                op = prev + "="
                lhs_end = i - 1
            return stmt[:lhs_end].strip(), op, stmt[i + 1:].rstrip(";").strip()
        i += 1
    return None


def classify(stmt):
    """(reads_mask, writes_mask, is_call, saves_mask) for one C++ statement."""
    r, w, c = _classify(stmt)
    s = stmt.strip()
    saves = 0
    m = SAVE_GF.match(s) or SAVE_V.match(s)
    if m and m.group(1) in NONVOL_UNITS:
        saves = BIT[m.group(1)]
    return r, w, c, saves


def _classify(stmt):
    s = stmt.strip()
    reads = writes = 0

    m = re.match(r"ctx\.(cr[0-7])\.(compare|setFromMask)\b", s)
    if m:
        writes |= mask(cr_units(int(m.group(1)[2])))
        for r in REF.finditer(s[m.end():]):
            for u in ref_units(r.group(1), r.group(2)):
                reads |= BIT[u]
        return reads, writes, False

    m = re.match(r"(--|\+\+)ctx\.(\w+)\.\w+;", s)
    if m:
        u = mask(ref_units(m.group(2), None))
        return u, u, False

    # vector store into a register: simde_mm_store_*((T*)ctx.vN.x, ...)
    # both spellings: simde_mm_store_si128((simde__m128i*)ctx.vN.u8, ...) and
    # simde_mm_store_ps(ctx.vN.f32, ...); a store whose first argument is a guest
    # ADDRESS ((base + ...)) is a memory store and falls through to the read scan
    m = re.match(r"simde_mm_store\w*\((?:\([\w ]+\*\))?ctx\.(v\d+)\.\w+,", s)
    if m:
        writes |= BIT[m.group(1)]
        for r in REF.finditer(s[m.end():]):
            for u in ref_units(r.group(1), r.group(2)):
                reads |= BIT[u]
        return reads, writes, False

    if not s.startswith(("if ", "if(", "switch")):
        a = assignment_split(s)
        if a:
            lhs, op, rhs = a
            lm = re.fullmatch(r"ctx\.(cr[0-7]|ctr|xer|reserved|r\d+|f\d+|v\d+)(?:\.(\w+))?(\[[^\]]+\])?", lhs)
            if lm:
                units = mask(ref_units(lm.group(1), lm.group(2)))
                writes |= units
                partial = bool(lm.group(3)) or (lm.group(1).startswith("v") and lm.group(2) not in ("u8",))
                if op != "=" or partial:
                    reads |= units
                for r in REF.finditer(rhs):
                    for u in ref_units(r.group(1), r.group(2)):
                        reads |= BIT[u]
                return reads, writes, bool(CALL.search(rhs))
    for r in REF.finditer(s):
        for u in ref_units(r.group(1), r.group(2)):
            reads |= BIT[u]
    return reads, writes, bool(CALL.search(s))


class Func:
    __slots__ = ("name", "file", "stmts", "comments", "succ")


def parse_functions(path):
    """Yield Func for every PPC_FUNC_IMPL body in one generated file."""
    with open(path) as fh:
        lines = fh.read().split("\n")
    i = 0
    n = len(lines)
    while i < n:
        m = re.match(r"PPC_FUNC_IMPL\(__imp__(\w+)\) \{", lines[i])
        if not m:
            i += 1
            continue
        fn = Func()
        fn.name = m.group(1)
        fn.file = os.path.basename(path)
        body = []
        last_comment = ""
        i += 1
        while i < n and lines[i] != "}":
            t = lines[i].strip()
            if t.startswith("//"):
                last_comment = t[3:]
            elif t and not re.match(r"(uint32_t ea|PPCRegister temp|PPCVRegister vTemp|PPCRegister env|PPC_FUNC_PROLOGUE)", t):
                body.append((t, last_comment))
            i += 1
        fn.stmts = [b[0] for b in body]
        fn.comments = [b[1] for b in body]
        build_cfg(fn)
        yield fn
        i += 1


def build_cfg(fn):
    stmts = fn.stmts
    n = len(stmts)
    labels = {}
    for k, s in enumerate(stmts):
        lm = LABEL.match(s)
        if lm:
            labels[lm.group(1)] = k
    # match `{` ... `}` blocks (if-blocks and switches)
    close = {}
    stack = []
    for k, s in enumerate(stmts):
        if s.endswith("{"):
            stack.append(k)
        elif s == "}":
            if stack:
                close[stack.pop()] = k
    succ = [None] * n
    in_switch = set()
    for k, s in enumerate(stmts):
        if s.startswith("switch") and s.endswith("{"):
            end = close.get(k, n - 1)
            targets = []
            for j in range(k + 1, end):
                in_switch.add(j)
                for g in GOTO.finditer(stmts[j]):
                    if g.group(1) in labels:
                        targets.append(labels[g.group(1)])
            succ[k] = targets
    for k, s in enumerate(stmts):
        if succ[k] is not None:
            continue
        nxt = [k + 1] if k + 1 < n else []
        if k in in_switch:
            succ[k] = []
            continue
        g = GOTO.search(s)
        if s.startswith("goto "):
            succ[k] = [labels[g.group(1)]] if g and g.group(1) in labels else []
        elif s.startswith("if") and g:
            succ[k] = nxt + ([labels[g.group(1)]] if g.group(1) in labels else [])
        elif s.startswith("if") and s.endswith("return;"):
            succ[k] = nxt
        elif s.startswith("if") and s.endswith("{"):
            end = close.get(k)
            succ[k] = nxt + ([end + 1] if end is not None and end + 1 < n else [])
        elif s in ("return;", "__builtin_unreachable();") or s.startswith("default: __builtin_unreachable"):
            succ[k] = []
        else:
            succ[k] = nxt
    fn.succ = succ


def analyse(fn, tracked):
    """Return (h1, h2): lists of (stmt index, units mask) for hazards on `tracked`."""
    n = len(fn.stmts)
    if n == 0:
        return [], []
    cls = [classify(s) for s in fn.stmts]
    undef_in = [0] * n   # H1: may be unwritten since entry
    stale_in = [0] * n   # H2: may be untouched since a call
    seen = [False] * n
    undef_in[0] = tracked
    seen[0] = True
    work = [0]
    while work:
        k = work.pop()
        r, w, call, _ = cls[k]
        u = undef_in[k] & ~w
        st = stale_in[k] & ~w
        if call:
            st |= VOLATILE & tracked
        for j in fn.succ[k]:
            nu = undef_in[j] | u
            ns = stale_in[j] | st
            if not seen[j] or nu != undef_in[j] or ns != stale_in[j]:
                undef_in[j], stale_in[j], seen[j] = nu, ns, True
                work.append(j)
    h1, h2 = [], []
    for k in range(n):
        if not seen[k]:
            continue
        r = cls[k][0] & tracked
        r1 = r & ~cls[k][3]   # a stack save of a non-volatile is not a use (see SAVE_GF)
        if r1 & undef_in[k]:
            h1.append((k, r1 & undef_in[k]))
        if r & stale_in[k]:
            h2.append((k, r & stale_in[k]))
    return h1, h2


def msr_check(fn):
    """H3: an mfmsr destination read by anything but mtmsrd before it is rewritten."""
    hits = []
    for k, c in enumerate(fn.comments):
        m = re.match(r"mfmsr (r\d+)$", c)
        if not m or not fn.stmts[k].startswith(f"ctx.{m.group(1)}.u64 = ctx.msr"):
            continue
        reg = m.group(1)
        bit = BIT[reg]
        # forward walk over the CFG until every path rewrites reg
        seen = set()
        work = list(fn.succ[k])
        while work:
            j = work.pop()
            if j in seen:
                continue
            seen.add(j)
            r, w, _, _ = classify(fn.stmts[j])
            if r & bit and not fn.stmts[j].startswith("ctx.msr ="):
                hits.append((k, j))
                continue
            if w & bit:
                continue
            work.extend(fn.succ[j])
    return hits


def units_str(m):
    return ",".join(u for u in UNITS if m & BIT[u])


ACCEPTED_PATH = os.path.join(REPO, "config", "local_register_accepted.txt")
TRIPWIRE_PATH = os.path.join(REPO, "runtime", "cpu", "local_register_tripwires.cpp")


def load_accepted():
    """{function: set(groups)} from config/local_register_accepted.txt."""
    acc = {}
    if not os.path.exists(ACCEPTED_PATH):
        return acc
    for line in open(ACCEPTED_PATH):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        fields = line.split(None, 2)
        acc[fields[0]] = set(fields[1].split(","))
    return acc


def group_of_units(m):
    return {g for g, gm in GROUPS.items() if m & gm}


def enabled_groups_from_config():
    path = os.path.join(REPO, "config", "CaseZero.toml")
    groups = []
    for line in open(path):
        m = re.match(r"\s*(\w+)\s*=\s*true\b", line)
        if m and m.group(1) in CONFIG_KEYS:
            groups.append(CONFIG_KEYS[m.group(1)])
    return groups


def self_test():
    """Known-answer functions. Each must produce exactly the stated hazards."""
    def fn_from(src):
        f = Func()
        f.name, f.file = "t", "t"
        f.stmts = [l.strip() for l in src.strip().split("\n") if l.strip() and not l.strip().startswith("//")]
        f.comments = [""] * len(f.stmts)
        build_cfg(f)
        return f
    cases = [
        ("clean compare/branch", "cr", """
            ctx.cr6.compare<int32_t>(ctx.r3.s32, 0, ctx.xer);
            if (ctx.cr6.eq) goto loc_1;
            ctx.r3.s64 = 1;
            loc_1:
            return;""", 0, 0),
        ("cr read at entry (split fragment)", "cr", """
            if (ctx.cr6.eq) goto loc_1;
            ctx.r3.s64 = 1;
            loc_1:
            return;""", 1, 0),
        ("cr defined on one path only", "cr", """
            if (ctx.r3.u32 == 0) goto loc_1;
            ctx.cr6.compare<int32_t>(ctx.r3.s32, 0, ctx.xer);
            loc_1:
            if (ctx.cr6.eq) return;
            return;""", 1, 0),
        ("ctr read after a call", "ctr", """
            ctx.ctr.u64 = ctx.r3.u64;
            sub_82000000(ctx, base);
            PPC_CALL_INDIRECT_FUNC(ctx.ctr.u32);
            return;""", 0, 1),
        ("ctr loop, clean", "ctr", """
            ctx.ctr.u64 = ctx.r4.u64;
            loc_1:
            --ctx.ctr.u64;
            if (ctx.ctr.u32 != 0) goto loc_1;
            return;""", 0, 0),
        ("carry consumed without producer", "xer", """
            ctx.r3.u64 = ctx.r3.u64 + ctx.r4.u64 + ctx.xer.ca;
            return;""", 1, 0),
        ("cr2 (non-volatile) after a call is fine", "cr", """
            ctx.cr2.compare<int32_t>(ctx.r3.s32, 0, ctx.xer);
            sub_82000000(ctx, base);
            if (ctx.cr2.eq) return;
            return;""", 0, 0),
        ("prologue save of r31 is not a use", "nonvol", """
            PPC_STORE_U64(ctx.r1.u32 + -16, ctx.r31.u64);
            ctx.r31.u64 = ctx.r3.u64;
            ctx.r3.u64 = PPC_LOAD_U32(ctx.r31.u32 + 4);
            ctx.r31.u64 = PPC_LOAD_U64(ctx.r1.u32 + -16);
            return;""", 0, 0),
        ("caller's r31 used as a pointer", "nonvol", """
            PPC_STORE_U64(ctx.r1.u32 + -16, ctx.r31.u64);
            ctx.r3.u64 = PPC_LOAD_U32(ctx.r31.u32 + 4);
            return;""", 1, 0),
        ("vector written by store_ps before use", "nonvol", """
            simde_mm_store_ps(ctx.v31.f32, simde_mm_mul_ps(simde_mm_load_ps(ctx.v1.f32), simde_mm_load_ps(ctx.v2.f32)));
            simde_mm_store_ps(ctx.v3.f32, simde_mm_load_ps(ctx.v31.f32));
            return;""", 0, 0),
        ("caller's r31 stored to the heap", "nonvol", """
            PPC_STORE_U32(ctx.r3.u32 + 8, ctx.r31.u32);
            return;""", 1, 0),
        ("conditional tail-call block", "cr", """
            ctx.cr6.compare<int32_t>(ctx.r3.s32, 0, ctx.xer);
            if (ctx.cr6.eq) {
            sub_82000000(ctx, base);
            return;
            }
            if (ctx.cr6.lt) return;
            return;""", 0, 0),
    ]
    bad = 0
    for name, g, src, e1, e2 in cases:
        h1, h2 = analyse(fn_from(src), GROUPS[g])
        ok = (len(h1), len(h2)) == (e1, e2)
        bad += not ok
        print(f"  {'ok  ' if ok else 'FAIL'} {name}: H1 {len(h1)} (want {e1}), H2 {len(h2)} (want {e2})")
    # the image's own positive control
    files = sorted(glob.glob(os.path.join(REPO, "ppc", "ppc_recomp.*.cpp")))
    flagged = 0
    found = 0
    for p in files:
        with open(p) as fh:
            text = fh.read()
            if "__imp____savefpr_" not in text and "__imp____savevmx_" not in text:
                continue
        for fn in parse_functions(p):
            if fn.name.startswith(("__savefpr_", "__savevmx_")):
                found += 1
                h1, _ = analyse(fn, GROUPS["nonarg"])
                if any(m & BIT["r12"] for _, m in h1):
                    flagged += 1
    ok = found > 0 and flagged == found
    bad += not ok
    print(f"  {'ok  ' if ok else 'FAIL'} image control: {flagged} of {found} r12-based ladders flagged under nonarg")
    return bad == 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--ppc", default=os.path.join(REPO, "ppc"))
    ap.add_argument("--groups", help="comma list of " + ",".join(list(GROUPS) + ["msr", "all"])
                    + "; default: the options enabled in config/CaseZero.toml")
    ap.add_argument("--examples", type=int, default=8, help="sites to print per register")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--list", metavar="FILE",
                    help="write one line per flagged function: name kind units")
    ap.add_argument("--no-accept", action="store_true",
                    help="ignore config/local_register_accepted.txt (show everything)")
    args = ap.parse_args()

    if args.self_test:
        print("self-test:")
        sys.exit(0 if self_test() else 1)

    groups = (args.groups.split(",") if args.groups else enabled_groups_from_config())
    if "all" in groups:
        groups = list(GROUPS) + ["msr"]
    tracked = 0
    for g in groups:
        if g != "msr":
            tracked |= GROUPS[g]
    print(f"groups: {','.join(groups) or '(none)'}")

    files = sorted(glob.glob(os.path.join(args.ppc, "ppc_recomp.*.cpp")),
                   key=lambda p: int(re.search(r"\.(\d+)\.cpp$", p).group(1)))
    if not files:
        sys.exit(f"no ppc/ppc_recomp.*.cpp under {args.ppc}")

    # ctx.xer.so: if anything writes it, the compare's copy of it is a real read.
    so_writers = 0
    already_local = 0
    nfunc = 0
    accepted = {} if args.no_accept else load_accepted()
    accepted_hits = defaultdict(int)
    listing = defaultdict(int)   # (name, kind) -> unit mask
    by_unit = {"H1": defaultdict(list), "H2": defaultdict(list)}
    funcs_hit = {"H1": set(), "H2": set()}
    msr_hits = []
    msr_sites = 0
    skipped_ladders = 0
    for p in files:
        with open(p) as fh:
            text = fh.read()
        so_writers += len(re.findall(r"\bctx\.xer\.so\s*=[^=]", text))
        for pat in (r"^\tPPCRegister r\d+\{\};", r"^\tPPCCRRegister cr\d\{\};", r"^\tPPCRegister ctr\{\};"):
            already_local += len(re.findall(pat, text, re.M))
        for fn in parse_functions(p):
            nfunc += 1
            if tracked & GROUPS["nonvol"] and fn.name.startswith(("__save", "__rest")):
                skipped_ladders += 1   # non_volatile_as_local elides every call to these
                continue
            if tracked:
                h1, h2 = analyse(fn, tracked)
                for kind, hs in (("H1", h1), ("H2", h2)):
                    for k, m in hs:
                        if fn.name in accepted and group_of_units(m) <= accepted[fn.name]:
                            accepted_hits[fn.name] += 1
                            continue
                        funcs_hit[kind].add(fn.name)
                        listing[(fn.name, kind)] |= m
                        for u in UNITS:
                            if m & BIT[u]:
                                by_unit[kind][u].append((fn.name, fn.file, fn.comments[k], fn.stmts[k]))
            if "msr" in groups:
                msr_sites += sum(1 for c in fn.comments if c.startswith("mfmsr "))
                for k, j in msr_check(fn):
                    msr_hits.append((fn.name, fn.comments[k], fn.comments[j]))

    print(f"functions analysed: {nfunc} in {len(files)} files"
          + (f" ({skipped_ladders} save/restore ladders skipped: non_volatile elides their calls)"
             if skipped_ladders else ""))
    if already_local:
        print(f"WARNING: {already_local} register locals already declared in ppc/ — those registers are "
              f"invisible to this check. Regenerate ppc/ with the options OFF to audit them.")
    print(f"xer.so writers in the image: {so_writers} "
          f"({'compare copies a constant 0 in both forms' if so_writers == 0 else 'NOT ZERO: xer.so must be tracked'})")

    total = 0
    for kind, title in (("H1", "read before any write on a path from entry"),
                        ("H2", "volatile read after a call, not rewritten since")):
        n_sites = sum(len(v) for v in by_unit[kind].values())
        total += n_sites
        print(f"\n{kind} ({title}): {n_sites} unit-sites in {len(funcs_hit[kind])} functions")
        for u in UNITS:
            sites = by_unit[kind].get(u)
            if not sites:
                continue
            print(f"  {u}: {len(sites)} sites in {len({s[0] for s in sites})} functions")
            for name, file, comment, stmt in sites[:args.examples]:
                print(f"      {name:<22} {file:<22} {comment:<28} {stmt[:90]}")
    if "msr" in groups:
        print(f"\nH3 (skip_msr: mfmsr result read by something other than mtmsrd): "
              f"{len(msr_hits)} of {msr_sites} mfmsr sites")
        for name, c1, c2 in msr_hits[:args.examples]:
            print(f"      {name:<22} {c1:<20} read by: {c2}")
        total += len(msr_hits)
    if so_writers and tracked & GROUPS["xer"]:
        total += 1
    if accepted:
        wires = open(TRIPWIRE_PATH).read() if os.path.exists(TRIPWIRE_PATH) else ""
        print(f"\naccepted (config/local_register_accepted.txt): "
              f"{sum(accepted_hits.values())} sites in {len(accepted_hits)} of {len(accepted)} listed functions")
        for name in sorted(accepted):
            if f"CZ_TRIPWIRE({name[4:]})" not in wires:
                print(f"  MISSING TRIPWIRE: {name} is accepted but has no CZ_TRIPWIRE in "
                      f"runtime/cpu/local_register_tripwires.cpp")
                total += 1
    if args.list:
        with open(args.list, "w") as fh:
            for (name, kind), m in sorted(listing.items()):
                fh.write(f"{name} {kind} {units_str(m)}\n")
    print(f"\n{'CLEAN' if total == 0 else 'HAZARDS'}: {total}")
    sys.exit(0 if total == 0 else 1)


if __name__ == "__main__":
    main()
