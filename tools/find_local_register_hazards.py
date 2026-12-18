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

NON_ARGUMENT + NON_VOLATILE (step 2) ARE GATED DIFFERENTLY. Their hazards are real
(__finally blocks take their parent's frame in r12, split halves continue with the
other half's registers), so "zero hazards" is not reachable. Instead our XenonRecomp
patch syncs the boundary of the functions that need it, and this tool SOLVES that list
(see "The sync solver" below): `--emit-sync` writes config/local_sync.toml, and the
default run fails if the committed list differs from a fresh solve or if any read
cannot be synced (a value left by an indirect call). Kernel imports are benign.

Run every check on an OPTIONS-OFF ppc/, which tools/gen_ppc_options_off.sh produces.

USAGE
    tools/gen_ppc_options_off.sh /tmp/cz_ppc_off
    python3 tools/find_local_register_hazards.py --ppc /tmp/cz_ppc_off   # the gate
    python3 tools/find_local_register_hazards.py --ppc /tmp/cz_ppc_off --emit-sync
    python3 tools/find_local_register_hazards.py --ppc /tmp/cz_ppc_off --emit-sync /tmp/x.toml --why sub_X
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


# Vector stack saves come in several encodings (stvx128, and stvlx128/stvrx128 that the
# recompiler expands into a byte loop over `ea`), so they are recognised from the
# INSTRUCTION, which every statement of it carries as its comment: a vector store whose
# address is r1 + rK or r12 + rK is a save of the caller's register.
VSAVE_INSN = re.compile(r"^stv\w*x(?:128)? (v\d+),(?:r1|r12),r\d+$")


ELEM_W = re.compile(r"^ctx\.(v\d+)\.(u32|s32|f32|u16|s16|u8|s8)\[(\d+)\] = (.*)$")
ELEM_BYTES = {"u32": 4, "s32": 4, "f32": 4, "u16": 2, "s16": 2, "u8": 1, "s8": 1}


def whole_vector_writes(stmts, comments):
    """{stmt index: unit} for element writes that, together with the other statements
    of the SAME instruction, write every element of the register (vslw128 and friends
    are emitted one element per statement). Each such write is a full definition: it
    does not read the register's old value, unless its right-hand side does."""
    out = {}
    k, n = 0, len(stmts)
    while k < n:
        j = k
        while j + 1 < n and comments[j + 1] == comments[k] and comments[k]:
            j += 1
        cover = defaultdict(set)
        for i in range(k, j + 1):
            m = ELEM_W.match(stmts[i])
            if m:
                cover[(m.group(1), m.group(2))].add(int(m.group(3)))
        for (reg, typ), idx in cover.items():
            if len(idx) * ELEM_BYTES[typ] == 16:
                for i in range(k, j + 1):
                    m = ELEM_W.match(stmts[i])
                    if m and m.group(1) == reg and f"ctx.{reg}." not in m.group(4):
                        out[i] = BIT[reg]
        k = j + 1
    return out


def save_units(comment):
    m = VSAVE_INSN.match(comment or "")
    return BIT[m.group(1)] if m and m.group(1) in NONVOL_UNITS else 0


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
    # `subfe rD,rA,rA` computes ~rA + rA + CA = all ones + CA: rA's value cannot matter
    s = re.sub(r"~ctx\.(r\d+)\.(u32|u64) \+ ctx\.\1\.\2", "ALLONES", s)
    s = re.sub(r"ALLONES < ~ctx\.r\d+\.(?:u32|u64)", "false", s)   # its carry: never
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
                # `ctx.v63 = vTemp;` assigns the whole register; `ctx.v63.u32[2] = ...` is
                # one element (whole_vector_writes handles a complete set of those)
                partial = bool(lm.group(3)) or (lm.group(1).startswith("v")
                                                and lm.group(2) not in (None, "u8"))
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
    for i, b in whole_vector_writes(fn.stmts, fn.comments).items():
        r, w, c, sv = cls[i]
        cls[i] = (r & ~b, w, c, sv)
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
        r1 = r & ~cls[k][3] & ~save_units(fn.comments[k])   # a stack save is not a use
        if r1 & undef_in[k]:
            h1.append((k, r1 & undef_in[k]))
        if r & stale_in[k]:
            h2.append((k, r & stale_in[k]))
    return h1, h2


# ---------------------------------------------------------------------------------
# The sync solver, for non_argument_as_local + non_volatile_as_local.
#
# Some functions really do take a value in a register the ABI says they cannot
# (a __finally block gets its parent's frame in r12 and reads the parent's r30/r31;
# a split function's second half continues with the first half's registers). For
# those, XenonRecomp's local_sync list (our patch) makes the BOUNDARY exact: a caller
# stores its locals for the callee's `regs` into ctx.spill before the call, the
# callee starts those locals from ctx.spill, writes its `out` registers back to
# ctx.spill on every exit, and the caller reloads `out` after the call. Everything
# else keeps the fast locals.
#
# The list is solved, not written by hand. Starting from nothing, repeat until stable:
#   * a function that reads a unit before writing it (H1) gets that unit in `regs`;
#   * a read of a volatile unit after a call to C, not rewritten since (H2), puts the
#     unit in C's `out` (C's own write must reach the caller);
#   * a function with a unit in `out` must not let a callee be the last writer of it
#     without syncing: the exit check is H2 applied at every exit, attributed the
#     same way;
#   * a call to a listed function reads its `regs` (H1 in the caller) and makes its
#     `out` exact (not stale) after the call.
# An H2 read whose stale value comes from an INDIRECT call cannot be synced and is a
# hazard; one from a kernel import is benign (host code never writes guest r0, r2,
# r11, r12, f0 or v32-v63) and is counted.
# ---------------------------------------------------------------------------------
SYNC_PATH = os.path.join(REPO, "config", "local_sync.toml")
SYNC_TRACKED = None   # set in solve_sync
DIRECT = re.compile(r"\b(sub_[0-9A-F]{8})\(ctx, base\);")


class SFunc:
    __slots__ = ("name", "cls", "succ", "pred", "callee", "exit", "insn")


def compact(fn):
    sf = SFunc()
    sf.name = fn.name
    n = len(fn.stmts)
    sf.cls, sf.callee, sf.exit = [], [], []
    whole = whole_vector_writes(fn.stmts, fn.comments)
    for k, st in enumerate(fn.stmts):
        r, w, call, saves = classify(st)
        r &= ~whole.get(k, 0)
        callee = None
        if call:
            m = DIRECT.search(st)
            if m:
                callee = m.group(1)
            elif "PPC_CALL_INDIRECT_FUNC" in st:
                callee = "*indirect"
            elif re.search(r"\b__(save|rest)\w*\(ctx, base\)", st):
                callee = None          # elided under non_volatile_as_local
                call = False
            elif "__imp__" in st:
                callee = "*import"
            else:
                callee = "*unknown"
        saves |= save_units(fn.comments[k])
        sf.cls.append((r & SYNC_TRACKED, w & SYNC_TRACKED, r & ~saves & SYNC_TRACKED))
        sf.callee.append(callee)
        sf.exit.append(("return;" in st) or (not fn.succ[k] and "unreachable" not in st))
    sf.insn = fn.comments
    sf.succ = fn.succ
    sf.pred = [[] for _ in range(n)]
    for k, ss in enumerate(fn.succ):
        for j in ss:
            sf.pred[j].append(k)
    return sf


def sync_analyse(sf, sync):
    """One function under the current sync table. Returns (new_regs, h2_reads, exit_reads)
    where h2_reads/exit_reads are lists of (stmt, units, inclusive) to attribute."""
    vol = VOLATILE & SYNC_TRACKED
    n = len(sf.cls)
    if n == 0:
        return 0, [], []
    own = sync.get(sf.name)
    own_regs, own_out = own if own else (0, 0)

    def effect(k):
        r, w, r1 = sf.cls[k]
        c = sf.callee[k]
        if c is None:
            return r1, w, 0, 0
        if c in sync:
            cr, co = sync[c]
            # the call reads the callee's regs; its out comes back exact (not stale)
            return r1 | cr, w, vol & ~co, co
        return r1, w, vol, 0

    undef_in = [0] * n
    stale_in = [0] * n
    seen = [False] * n
    undef_in[0] = SYNC_TRACKED & ~own_regs
    seen[0] = True
    work = [0]
    eff = [effect(k) for k in range(n)]
    while work:
        k = work.pop()
        _, w, clob, fresh = eff[k]
        u = undef_in[k] & ~w
        st = (stale_in[k] & ~w & ~fresh) | clob
        for j in sf.succ[k]:
            nu = undef_in[j] | u
            ns = stale_in[j] | st
            if not seen[j] or nu != undef_in[j] or ns != stale_in[j]:
                undef_in[j], stale_in[j], seen[j] = nu, ns, True
                work.append(j)
    need = 0
    h2, ex = [], []
    for k in range(n):
        if not seen[k]:
            continue
        r1, w, clob, fresh = eff[k]
        need |= r1 & undef_in[k]
        rr = sf.cls[k][0] & vol
        if sf.callee[k] in sync:
            rr |= sync[sf.callee[k]][0] & vol
        if rr & stale_in[k]:
            h2.append((k, rr & stale_in[k], False))
        if own_out and sf.exit[k]:
            post = (stale_in[k] & ~w & ~fresh) | clob
            if post & own_out:
                ex.append((k, post & own_out, True))
    return need & ~own_regs, h2, ex


def attribute(sf, sync, k, units, inclusive):
    """The callees whose call left `units` stale at statement k. {callee: units}"""
    out = defaultdict(int)
    seen = set()
    work = [(k, units)] if inclusive else [(p, units) for p in sf.pred[k]]
    while work:
        j, u = work.pop()
        if (j, u) in seen or not u:
            continue
        seen.add((j, u))
        r, w, _ = sf.cls[j]
        c = sf.callee[j]
        if c is not None:
            fresh = sync[c][1] if c in sync else 0
            hit = u & ~fresh
            if hit:
                out[c] |= hit
            u = 0   # a call ends the walk: it is either the culprit or (synced) exact
        else:
            u &= ~w
        if u:
            work.extend((p, u) for p in sf.pred[j])
    return out


def solve_sync(files, log=print):
    global SYNC_TRACKED
    SYNC_TRACKED = GROUPS["nonarg"] | GROUPS["nonvol"]
    funcs = {}
    callers = defaultdict(set)
    for p in files:
        for fn in parse_functions(p):
            if fn.name.startswith(("__save", "__rest")):
                continue
            sf = compact(fn)
            funcs[sf.name] = sf
            for c in sf.callee:
                if c and not c.startswith("*"):
                    callers[c].add(sf.name)
    log(f"sync solver: {len(funcs)} functions")
    sync = {}            # name -> [regs, out]
    why = {}             # (name, "regs"|"out") -> the first reason, for --why
    bad = defaultdict(int)   # unresolvable: (function, kind) -> units
    benign = 0
    dirty = set(funcs)
    rounds = 0
    while dirty:
        rounds += 1
        changed = set()
        bad.clear()
        benign = 0
        for name in sorted(dirty):
            sf = funcs[name]
            need, h2, ex = sync_analyse(sf, sync)
            if need:
                e = sync.setdefault(name, [0, 0])
                e[0] |= need
                changed.add(name)
                why.setdefault((name, "regs"), f"reads {units_str(need)} before writing it")
            for k, units, inc in h2 + ex:
                for c, u in attribute(sf, sync, k, units, inc).items():
                    if c == "*import":
                        benign += 1
                    elif c.startswith("*"):
                        bad[(name, c)] |= u
                    elif c in funcs:
                        e = sync.setdefault(c, [0, 0])
                        if u & ~e[1]:
                            e[1] |= u
                            changed.add(c)
                            why.setdefault((c, "out"), f"{name} {'returns with' if inc else 'reads'} "
                                           f"{units_str(u)} left by it (stmt {k}: {sf_line(funcs, name, k)})")
        # everything whose view of the table changed: the changed functions and their callers
        dirty = set()
        for c in changed:
            dirty.add(c)
            dirty |= callers.get(c, set())
        log(f"  round {rounds}: {len(changed)} changed, {len(sync)} listed")
    solve_sync.why = why
    return sync, dict(bad), benign, funcs


def sf_line(funcs, name, k):
    return getattr(funcs[name], "insn", [""] * (k + 1))[k]


def write_sync(path, sync):
    with open(path, "w") as fh:
        fh.write("# GENERATED by tools/find_local_register_hazards.py --emit-sync from a ppc/\n"
                 "# generated with the register options OFF. Do not edit: regenerate.\n"
                 "#\n"
                 "# XenonRecomp's local_sync list (our patch, docs/register-locals.md): for each\n"
                 "# function, the guest registers whose value must cross its call boundary even\n"
                 "# though non_argument/non_volatile_as_local keep them in C++ locals. `regs` are\n"
                 "# stored by the caller and loaded by the callee; `out` are written back by the\n"
                 "# callee and reloaded by the caller.\n\n")
        for name in sorted(sync):
            regs, out = sync[name]
            fh.write(f'[[local_sync]]\naddress = 0x{name[4:]}\n'
                     f'regs = [{", ".join(chr(34) + u + chr(34) for u in UNITS if (regs | out) & BIT[u])}]\n'
                     f'out = [{", ".join(chr(34) + u + chr(34) for u in UNITS if out & BIT[u])}]\n\n')


def read_sync(path):
    sync = {}
    if not os.path.exists(path):
        return None
    cur = None
    for line in open(path):
        m = re.match(r"address = 0x([0-9A-F]+)", line)
        if m:
            cur = "sub_" + m.group(1)
            sync[cur] = [0, 0]
        m = re.match(r"(regs|out) = \[(.*)\]", line)
        if m and cur:
            v = mask(x.strip().strip('"') for x in m.group(2).split(",") if x.strip())
            sync[cur][0 if m.group(1) == "regs" else 1] = v
    # the file stores regs as regs|out; normalise to the solver's form
    for k, (r, o) in sync.items():
        sync[k] = [r & ~o, o]
    return sync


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


def self_test(ppc):
    """Known-answer functions. Each must produce exactly the stated hazards."""
    def fn_from(src):
        f = Func()
        f.name, f.file = "t", "t"
        rows = [l.strip() for l in src.strip().split("\n") if l.strip() and not l.strip().startswith("//")]
        f.stmts = [r.split("  //@ ")[0] for r in rows]
        f.comments = [r.split("  //@ ")[1] if "  //@ " in r else "" for r in rows]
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
        ("stvlx128 stack save of v64 is not a use", "nonvol", """
            ea = ctx.r1.u32 + ctx.r6.u32;  //@ stvlx128 v64,r1,r6
            for (size_t i = 0; i < (16 - (ea & 0xF)); i++)  //@ stvlx128 v64,r1,r6
            PPC_STORE_U8(ea + i, ctx.v64.u8[15 - i]);  //@ stvlx128 v64,r1,r6
            return;""", 0, 0),
        ("stvlx128 of v64 to the heap is a use", "nonvol", """
            ea = ctx.r3.u32 + ctx.r6.u32;  //@ stvlx128 v64,r3,r6
            PPC_STORE_U8(ea, ctx.v64.u8[15]);  //@ stvlx128 v64,r3,r6
            return;""", 1, 0),
        ("vslw128 element-wise full write is not a read", "nonarg", """
            simde_mm_store_si128((simde__m128i*)ctx.v60.u8, simde_mm_set1_epi32(int(0xFFFFFFFF)));
            ctx.v57.u32[0] = ctx.v60.u32[0] << (ctx.v60.u8[0] & 0x1F);  //@ vslw128 v57,v60,v60
            ctx.v57.u32[1] = ctx.v60.u32[1] << (ctx.v60.u8[4] & 0x1F);  //@ vslw128 v57,v60,v60
            ctx.v57.u32[2] = ctx.v60.u32[2] << (ctx.v60.u8[8] & 0x1F);  //@ vslw128 v57,v60,v60
            ctx.v57.u32[3] = ctx.v60.u32[3] << (ctx.v60.u8[12] & 0x1F);  //@ vslw128 v57,v60,v60
            simde_mm_store_ps(ctx.v3.f32, simde_mm_load_ps(ctx.v57.f32));
            return;""", 0, 0),
        ("whole-struct vector assignment is a full write", "nonarg", """
            ctx.v63 = vTemp;
            simde_mm_store_ps(ctx.v3.f32, simde_mm_load_ps(ctx.v63.f32));
            return;""", 0, 0),
        ("one element written is still a read", "nonarg", """
            ctx.v57.u32[0] = ctx.v3.u32[0];  //@ vinsert v57
            simde_mm_store_ps(ctx.v3.f32, simde_mm_load_ps(ctx.v57.f32));
            return;""", 1, 0),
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
    files = sorted(glob.glob(os.path.join(ppc, "ppc_recomp.*.cpp")))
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
    print(f"  {'ok  ' if ok else 'FAIL'} image control: {flagged} of {found} r12-based ladders flagged under nonarg"
          + ("" if ok else f" (needs an OPTIONS-OFF ppc/: --ppc, tools/gen_ppc_options_off.sh; read {ppc})"))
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
    ap.add_argument("--emit-sync", metavar="FILE", nargs="?", const=SYNC_PATH,
                    help="solve the local_sync list and write it (default config/local_sync.toml)")
    ap.add_argument("--why", metavar="FUNC", action="append", default=[],
                    help="with --emit-sync: print why FUNC is listed, following out-chains")
    ap.add_argument("--no-accept", action="store_true",
                    help="ignore config/local_register_accepted.txt (show everything)")
    args = ap.parse_args()

    if args.self_test:
        print("self-test:")
        sys.exit(0 if self_test(args.ppc) else 1)

    files = sorted(glob.glob(os.path.join(args.ppc, "ppc_recomp.*.cpp")),
                   key=lambda p: int(re.search(r"\.(\d+)\.cpp$", p).group(1)))
    if args.emit_sync:
        sync, bad, benign, _ = solve_sync(files)
        write_sync(args.emit_sync, {k: v for k, v in sync.items()})
        for fname in args.why:
            seen = set()
            while fname and fname not in seen:
                seen.add(fname)
                nxt = None
                for kind in ("regs", "out"):
                    r = solve_sync.why.get((fname, kind))
                    if r:
                        print(f"  why {fname} {kind}: {r}")
                        if kind == "out":
                            nxt = r.split()[0]
                fname = nxt
        print(f"wrote {len(sync)} entries to {args.emit_sync}; kernel-import H2 reads (benign): {benign}")
        for (name, c), u in sorted(bad.items()):
            print(f"  UNRESOLVABLE: {name} reads {units_str(u)} left by an {c[1:]} call")
        sys.exit(1 if bad else 0)

    groups = (args.groups.split(",") if args.groups else enabled_groups_from_config())
    if "all" in groups:
        groups = list(GROUPS) + ["msr"]
    print(f"groups: {','.join(groups) or '(none)'}")
    sync_failures = 0
    if "nonarg" in groups or "nonvol" in groups:
        # These two are gated by the solved local_sync list, not by "no hazards": the
        # hazards are real and the list is what makes them exact. The gate is that the
        # committed list equals a fresh solve, and that nothing is unresolvable.
        if not {"nonarg", "nonvol"} <= set(groups):
            sys.exit("nonarg and nonvol must be checked together (see the module docstring)")
        sync, bad, benign, _ = solve_sync(files, log=lambda *a: None)
        committed = read_sync(SYNC_PATH)
        print(f"local_sync: solved {len(sync)} functions; committed {SYNC_PATH}: "
              f"{'MISSING' if committed is None else len(committed)}")
        if committed is None:
            sync_failures += 1
        else:
            solved = {k: [v[0] & ~v[1], v[1]] for k, v in sync.items()}
            for name in sorted(set(solved) | set(committed)):
                a, b = solved.get(name), committed.get(name)
                if a != b:
                    sync_failures += 1
                    if sync_failures <= args.examples:
                        print(f"  STALE {name}: solved {a and (units_str(a[0]), units_str(a[1]))} "
                              f"committed {b and (units_str(b[0]), units_str(b[1]))}")
            if sync_failures:
                print(f"  {sync_failures} entries differ: regenerate with --emit-sync and review the diff")
        for (name, c), u in sorted(bad.items()):
            print(f"  UNRESOLVABLE: {name} reads {units_str(u)} left by an {c[1:]} call")
            sync_failures += 1
        groups = [g for g in groups if g not in ("nonarg", "nonvol")]
    tracked = 0
    for g in groups:
        if g != "msr":
            tracked |= GROUPS[g]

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
        # An accepted function must stay UNREACHABLE: one that a non-accepted function
        # calls (a fall-through tail call counts) gets its caller's registers, and its
        # acceptance is void. This is how memset's tail stopped being unreachable.
        for p in files:
            with open(p) as fh:
                text = fh.read()
            for m in re.finditer(r"PPC_FUNC_IMPL\(__imp__(\w+)\) \{(.*?)\n\}", text, re.S):
                caller, body = m.group(1), m.group(2)
                if caller in accepted:
                    continue
                for c in set(re.findall(r"\b(sub_[0-9A-F]{8})\(ctx, base\);", body)) & set(accepted):
                    print(f"  ACCEPTED BUT CALLED: {c} is called by {caller}; its acceptance is void")
                    total += 1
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
    total += sync_failures
    print(f"\n{'CLEAN' if total == 0 else 'HAZARDS'}: {total}")
    sys.exit(0 if total == 0 else 1)


if __name__ == "__main__":
    main()
