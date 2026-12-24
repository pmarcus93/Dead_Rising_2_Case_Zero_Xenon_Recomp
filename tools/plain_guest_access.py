"""Let the host compiler optimise the recompiled code's loads and stores.

WHY THIS EXISTS. XenonRecomp emits every guest memory access as `volatile`, 704,542 of them,
so the host compiler may not keep a loaded value in a register, merge two loads of one field
or move a load out of a loop. That is needed only where a loop WAITS on memory. Dropping it
everywhere else took 0.5 to 1.1 ms off a crowd frame (docs/perf-more-cores.md).

    python tools/plain_guest_access.py ppc OUT    write OUT/ppc_recomp.*.cpp and ppc_plain.h
    python tools/plain_guest_access.py --test     loops with a known answer; exit 1 = broken

The build runs it (CZ_PPC_PLAIN in runtime/CMakeLists.txt); ppc/ itself is never changed.
A file whose text comes out the same is not rewritten, so it is not recompiled either.

WHAT IT RESTS ON. The guest CPU is weakly ordered, so wherever ORDER matters the guest code
already has a barrier (lwsync, eieio, sync, or a lwarx/stwcx. pair), and those still stop
the compiler. What a barrier does not cover is PROGRESS: `while (!flag);` read once and never
again is an endless loop. So an access stays volatile if it can repeat, with no call and no
barrier on the way round, at an address not SHOWN to change on every way round. "Shown" is
narrow: the address must come round the loop through an addition or a load, must not be set
afresh each turn, and must change on the path that waits as well as on the one that moves on
(`while (!*p); ++p;` changes p, but not while it waits). Anything unclear stays volatile.
"""
import collections, concurrent.futures as cf, glob, os, re, sys
HEAD = re.compile(r"^PPC_FUNC_IMPL\(__imp__(sub_[0-9A-F]{8})\) \{$")
LABEL = re.compile(r"^(loc_[0-9A-F]+):")
GOTO = re.compile(r"goto (loc_[0-9A-F]+);")
OPAQUE = re.compile(r"\bsub_\w+\(ctx, base\);|__imp__\w+\(ctx, base\);|INDIRECT|PPC_LWSYNC|PPC_EIEIO|atomic_|__sync|setjmp|longjmp|\}\(\);")
ACCESS = re.compile(r"PPC_(?:MM_)?(LOAD|STORE)_U(8|16|32|64)\(")
SET = re.compile(r"^\s+(?:--)?(?:ctx\.)?((?:r|f|v)\d+|ea|temp|ctr|reserved)(?:\.\w+(?:\[[^]]*\])?)?\s*(?:=|;)")
REG = re.compile(r"\b((?:r|f|v)\d+|ea|temp|ctr|reserved)\b")
def address(l, at):
    """the first argument of the macro whose '(' is at at-1"""
    depth, i = 0, at
    while depth or l[i] not in ",)":
        depth += (l[i] == "(") - (l[i] == ")"); i += 1
    return l[at:i]

def polled(B):
    """Lines of a body whose guest accesses must stay volatile."""
    lab = {m[1]: i for i, l in enumerate(B) if (m := LABEL.match(l))}
    n = len(B); succ = [[] for _ in B]; back = False
    opaque = [bool(OPAQUE.search(l)) for l in B]
    for i, l in enumerate(B):
        s = l.strip(); go = GOTO.findall(l)
        for g in go:
            succ[i].append(lab[g]); back |= lab[g] <= i
        if s.endswith("{") and s.startswith("if ("):      # the block may be skipped
            j = i
            while B[j].strip() != "}": j += 1
            succ[i].append(j)
        if not (s.startswith("goto ") or s == "return;" or "__builtin_trap" in s) and i + 1 < n: succ[i].append(i + 1)
    if not back: return set()
    # strongly connected parts of the graph without the opaque lines (Tarjan, no recursion)
    num, low, on, st, parts, c = {}, {}, set(), [], [], 0
    for root in range(n):
        if root in num or opaque[root]: continue
        work = [(root, 0)]
        while work:
            v, k = work.pop()
            if k == 0: num[v] = low[v] = c; c += 1; st.append(v); on.add(v)
            again = False
            while k < len(succ[v]):
                w = succ[v][k]; k += 1
                if opaque[w]: continue
                if w not in num: work.append((v, k)); work.append((w, 0)); again = True; break
                if w in on: low[v] = min(low[v], num[w])
            if again: continue
            if low[v] == num[v]:
                part = []
                while True:
                    w = st.pop(); on.discard(w); part.append(w)
                    if w == v: break
                if len(part) > 1 or v in succ[v]: parts.append(part)
            if work: u = work[-1][0]; low[u] = min(low[u], low[v])
    keep = set()
    for part in parts:
        P = set(part); uses = [i for i in part if ACCESS.search(B[i])]
        if not uses: continue
        if any("inl_" in B[i] for i in part): keep |= set(uses); continue   # registers change unseen
        pred = collections.defaultdict(list)
        for i in part:
            for w in succ[i]:
                if w in P: pred[w].append(i)
        sets = {i: m[1] for i in part if not B[i].strip().startswith("//") and (m := SET.match(B[i]))}
        memo = {}
        def defs(reg, at):
            """definitions of reg, inside the loop, that reach the line at"""
            if (reg, at) in memo: return memo[reg, at]
            seen, todo, got = set(), list(pred[at]), set()
            while todo:
                i = todo.pop()
                if i in seen: continue
                seen.add(i)
                if sets.get(i) == reg: got.add(i)
                else: todo += pred[i]
            memo[reg, at] = got
            return got
        graph = {}
        def expand(i):
            todo = [i]
            while todo:
                d = todo.pop()
                if d in graph: continue
                l = B[d]; rhs = l.split("=", 1)[1] if "=" in l else l
                src = set(REG.findall(rhs)) | ({sets[d]} if "--" in l or re.search(r"\.u(8|16)\[|\.u32 = ", l) and sets[d][0] == "v" else set())
                graph[d] = set().union(*(defs(r, d) for r in src)) if src else set()
                todo += graph[d]
        def step(d): return "PPC_LOAD" in B[d] or "--" in B[d] or re.search(r" [-+] ", B[d].split("=", 1)[-1])
        def varies(d):
            """d, or something it is computed from, feeds itself round the loop"""
            expand(d); up, todo = set(), [d]
            while todo:
                x = todo.pop()
                if x in up: continue
                up.add(x); todo += graph[x]
            for x in up:
                if not step(x): continue
                seen, todo = set(), list(graph[x])
                while todo:
                    y = todo.pop()
                    if y == x: return True
                    if y in seen: continue
                    seen.add(y); todo += graph[y]
            return False
        def moves(r, i):
            """r differs at line i on every way round the loop back to i"""
            ds = defs(r, i)
            if not ds or not all(varies(d) for d in ds): return False
            up, todo = set(), list(ds)
            while todo:
                x = todo.pop()
                if x not in up: up.add(x); todo += graph[x]
            # a value set afresh each turn (an inner walk restarted by an outer wait)
            if any(sets[x] == r and not varies(x) for x in up): return False
            # `while (!*p); ++p;` changes p, but not on the way round that waits
            steps = {x for x in up if step(x) and varies(x)}
            seen, todo = set(), [w for w in succ[i] if w in P]
            if i in steps: return True
            while todo:
                x = todo.pop()
                if x == i: return False
                if x in seen or x in steps: continue
                seen.add(x); todo += [w for w in succ[x] if w in P]
            return True
        for i in uses:
            # Every access on the line must be shown to move on its own account.
            for m in ACCESS.finditer(B[i]):
                if not any(moves(r, i) for r in set(REG.findall(address(B[i], m.end())))): keep.add(i); break
    return keep

def plain(B, stat):
    keep = polled(B)
    for i, l in enumerate(B):
        k = len(ACCESS.findall(l)) if not l.strip().startswith("//") else 0
        if not k: continue
        stat["accesses"] += k
        if i in keep: stat["kept volatile"] += k
        elif "PPC_MM_" not in l: B[i] = ACCESS.sub(r"PPC_PLAIN_\1_U\2(", l)
    return B

HEADER = """// Generated by tools/plain_guest_access.py: guest accesses that no loop waits on.
#pragma once
""" + "".join(f"""typedef uint{n}_t __attribute__((may_alias, aligned(1))) ppc_u{n};
#define PPC_PLAIN_LOAD_U{n}(x) {s}(*(ppc_u{n}*)(base + (x)))
#define PPC_PLAIN_STORE_U{n}(x, y) *(ppc_u{n}*)(base + (x)) = {s}(y)
""" for n, s in ((8, ""), (16, "__builtin_bswap16"), (32, "__builtin_bswap32"), (64, "__builtin_bswap64")))
INCLUDE = '#include "ppc_recomp_shared.h"\n'

def read(p): return open(p, encoding="utf-8", newline="").read().replace("\r\n", "\n")
def write(p, t):
    if not os.path.exists(p) or read(p) != t: open(p, "w", encoding="utf-8", newline="").write(t)

def one(job):
    f, out = job
    L = read(f).split("\n"); N, i, stat = [], 0, collections.Counter()
    while i < len(L):
        j = i + 1
        if HEAD.match(L[i]):
            while L[j] != "}": j += 1
            N += plain(L[i:j], stat)
        else: N.append(L[i])
        i = j
    t = "\n".join(N)
    # A lwarx is emitted as a bare load; with its neighbours no longer volatile it must be.
    for n in (32, 64): t = t.replace(f"= *(uint{n}_t*)(base", f"= *(volatile uint{n}_t*)(base")
    if INCLUDE not in t: sys.exit(f"{f}: no include of ppc_recomp_shared.h; has the recompiler's output changed?")
    write(os.path.join(out, os.path.basename(f)), t.replace(INCLUDE, INCLUDE + '#include "ppc_plain.h"\n', 1))
    return stat

LD = "\tr11.u64 = PPC_LOAD_U32(ctx.r3.u32 + 0);"; UP = "\tctx.r3.s64 = ctx.r3.s64 + 4;"
CASES = {
"plain spin":([ "loc_1:",LD,"\tif (cr6.eq) goto loc_1;"],1),
"spin then advance":(["loc_1:",LD,"\tif (cr6.eq) goto loc_1;",UP,"\tif (!cr6.eq) goto loc_1;"],1),
"address from constants":(["loc_1:","\tctx.r3.s64 = -2108358656;",LD,"\tif (cr6.eq) goto loc_1;"],1),
"walk restarted by a wait":(["loc_0:","\tctx.r3.u64 = r30.u64;","loc_1:",LD,UP,"\tif (cr6.eq) goto loc_1;","\tif (cr0.eq) goto loc_0;"],1),
"walk, step before load":(["loc_0:","\tctx.r3.u64 = r30.u64;","loc_1:",UP,LD,"\tif (cr6.eq) goto loc_1;","\tif (cr0.eq) goto loc_0;"],1),
"array walk":(["loc_1:",LD,UP,"\tif (!cr6.eq) goto loc_1;"],0),
"list walk":(["loc_1:","\tctx.r3.u64 = PPC_LOAD_U32(ctx.r3.u32 + 4);","\tif (!cr6.eq) goto loc_1;"],0),
"call in the loop":(["loc_1:",LD,"\tsub_82000000(ctx, base);","\tif (cr6.eq) goto loc_1;"],0),
"no loop":([LD,"\treturn;"],0)}

def test():
    bad = 0
    for name, (B, want) in CASES.items():
        B = B + ["\treturn;"]; got = int(any("PPC_LOAD" in B[i] for i in polled(B)))
        bad += got != want; print("ok  " if got == want else "FAIL", name)
    return bad

if __name__ == "__main__":
    if sys.argv[1:] == ["--test"]: sys.exit(test() > 0)
    if len(sys.argv) != 3: sys.exit(__doc__)
    src, out = sys.argv[1:]; files = glob.glob(os.path.join(src, "ppc_recomp.*.cpp"))
    if not files: sys.exit(f"no ppc_recomp.*.cpp in {src}")
    os.makedirs(out, exist_ok=True); write(os.path.join(out, "ppc_plain.h"), HEADER)
    for f in set(map(os.path.basename, glob.glob(os.path.join(out, "ppc_recomp.*.cpp")))) - set(map(os.path.basename, files)):
        os.remove(os.path.join(out, f))
    total = collections.Counter()
    with cf.ProcessPoolExecutor(min(6, os.cpu_count() or 1)) as ex:
        for s in ex.map(one, [(f, out) for f in files]): total += s
    print(f"{total['accesses']} guest accesses, {total['kept volatile']} left volatile")
