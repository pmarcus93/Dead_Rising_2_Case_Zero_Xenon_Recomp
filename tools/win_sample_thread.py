"""Sampling profiler for ONE thread of a running Windows process, by default the renderer's.

WHY THIS EXISTS. Linux has perf and macOS has xctrace; on Windows this port had only its own
phase timers, which have charged costs to the wrong phase three times (perf-plan-part122.md
§7). This suspends the thread ~400 times a second, reads its instruction pointer and the top
of its stack, resumes it, and symbolizes afterwards with the binary's PDB. No admin rights,
no driver, nothing in the runtime.

WHAT A SAMPLE SAYS. Time, not cycles: a thread waiting in the kernel is sampled there too, so
an idle spin or a park shows up under its own function and has to be read as idle. A sample
outside the exe (the Vulkan driver, ntdll) is charged to the first return address on the stack
that points into the exe. That is a scan, not an unwind: a stale address can misname a caller,
so trust the module split first and the caller names in bulk only.

HOW THE THREAD IS FOUND. By --tid (tools/thread_cpu.py lists them with names), or without one
every busy thread is sampled briefly and the one whose samples and stacks most often fall in
--marker wins.

    python tools/win_sample_thread.py record <pid> out.json [--seconds 30]
    python tools/win_sample_thread.py report out.json [--lines 40]
"""
import argparse, bisect, collections, ctypes as C, json, os, random, subprocess, sys, time
from ctypes import wintypes as W

k32 = C.WinDLL("kernel32", use_last_error=True)
psapi = C.WinDLL("psapi")
CONTEXT_SIZE, CONTROL, RSP, RIP = 1232, 0x100001, 0x98, 0xF8   # x64 CONTEXT layout
STACK = 4096

class THREADENTRY32(C.Structure):
    _fields_ = [("size", W.DWORD), ("u", W.DWORD), ("tid", W.DWORD), ("pid", W.DWORD),
                ("pri", W.LONG), ("d", W.LONG), ("f", W.DWORD)]
class MODULEINFO(C.Structure):
    _fields_ = [("base", C.c_void_p), ("size", W.DWORD), ("entry", C.c_void_p)]
for f, a, r in (("OpenProcess", [W.DWORD, W.BOOL, W.DWORD], W.HANDLE), ("OpenThread", [W.DWORD, W.BOOL, W.DWORD], W.HANDLE),
                ("CreateToolhelp32Snapshot", [W.DWORD, W.DWORD], W.HANDLE), ("SuspendThread", [W.HANDLE], W.DWORD),
                ("ResumeThread", [W.HANDLE], W.DWORD), ("GetThreadContext", [W.HANDLE, C.c_void_p], W.BOOL),
                ("ReadProcessMemory", [W.HANDLE, C.c_void_p, C.c_void_p, C.c_size_t, C.c_void_p], W.BOOL)):
    getattr(k32, f).argtypes, getattr(k32, f).restype = a, r
k32.Thread32First.argtypes = k32.Thread32Next.argtypes = [W.HANDLE, C.c_void_p]
k32.GetThreadTimes.argtypes = [W.HANDLE] + [C.c_void_p] * 4
psapi.EnumProcessModulesEx.argtypes = [W.HANDLE, C.c_void_p, W.DWORD, C.c_void_p, W.DWORD]
psapi.GetModuleInformation.argtypes = [W.HANDLE, C.c_void_p, C.c_void_p, W.DWORD]
psapi.GetModuleFileNameExW.argtypes = [W.HANDLE, C.c_void_p, W.LPWSTR, W.DWORD]

def modules(proc):
    arr, need = (C.c_void_p * 1024)(), W.DWORD()
    psapi.EnumProcessModulesEx(proc, arr, C.sizeof(arr), C.byref(need), 3)
    out = []
    for h in arr[:need.value // 8]:
        mi, name = MODULEINFO(), C.create_unicode_buffer(520)
        psapi.GetModuleInformation(proc, h, C.byref(mi), C.sizeof(mi))
        psapi.GetModuleFileNameExW(proc, h, name, 520)
        out.append((mi.base, mi.size, name.value))
    return sorted(out)

def cpu(h):
    t = [C.c_ulonglong() for _ in range(4)]
    k32.GetThreadTimes(h, *[C.byref(x) for x in t])
    return t[2].value + t[3].value

def sample(proc, h, buf, stack):
    """(rip, stack bytes) or None. Nothing between suspend and resume may allocate a lock the
    target could hold; it is another process, so none can."""
    if k32.SuspendThread(h) == 0xFFFFFFFF:
        return None
    try:
        C.c_uint32.from_address(buf + 0x30).value = CONTROL
        if not k32.GetThreadContext(h, buf):
            return None
        rsp = C.c_uint64.from_address(buf + RSP).value
        ok = k32.ReadProcessMemory(proc, rsp, stack, STACK, None)
    finally:
        k32.ResumeThread(h)
    return C.c_uint64.from_address(buf + RIP).value, (stack.raw if ok else b"")

def record(a):
    C.WinDLL("winmm").timeBeginPeriod(1)
    proc = k32.OpenProcess(0x0410, False, a.pid)
    mods = modules(proc)
    exe = next(m for m in mods if m[2].lower().endswith(".exe"))
    raw = C.create_string_buffer(CONTEXT_SIZE + 16)
    buf = (C.addressof(raw) + 15) & ~15
    stack = C.create_string_buffer(STACK)
    snap, te, ths = k32.CreateToolhelp32Snapshot(4, 0), THREADENTRY32(), {}
    te.size = C.sizeof(te)
    ok = k32.Thread32First(snap, C.byref(te))
    while ok:
        if te.pid == a.pid:
            h = k32.OpenThread(0x004A, False, te.tid)
            if h: ths[te.tid] = h
        ok = k32.Thread32Next(snap, C.byref(te))
    c0 = {t: cpu(h) for t, h in ths.items()}
    time.sleep(1)
    busy = sorted(ths, key=lambda t: c0[t] - cpu(ths[t]))[:10]
    def grab(tid, seconds):
        out, end = [], time.time() + seconds
        while time.time() < end:
            s = sample(proc, ths[tid], buf, stack)
            if s:
                rip, st = s
                words = [int.from_bytes(st[i:i + 8], "little") for i in range(0, len(st), 8)]
                out.append((rip, [w for w in words if exe[0] <= w < exe[0] + exe[1]][:12]))
            time.sleep(random.choice((0.001, 0.002)))   # jittered: never in step with a frame
        return out
    def rva(s): return [[r - exe[0] for r in [x[0]] + x[1]] for x in s]
    score = {a.tid: 1} if a.tid else {}
    for t in busy if not a.tid else ():
        names = symbolize(exe[2], {r for s in rva(grab(t, 0.4)) for r in s if 0 <= r < exe[1]})
        score[t] = sum(any(a.marker in f for f, _ in fr) for fr in names.values())
    tid = max(score, key=score.get)
    print("candidate threads (marker hits):", score, "->", tid)
    if not score[tid]:
        sys.exit("no thread matched --marker")
    c, t0 = cpu(ths[tid]), time.time()
    s = grab(tid, a.seconds)
    json.dump(dict(exe=exe[2], base=exe[0], size=exe[1], mods=mods, samples=s, tid=tid,
                   cpu_share=(cpu(ths[tid]) - c) / 1e7 / (time.time() - t0)), open(a.out, "w"))
    print(len(s), "samples")

def symbolize(exe, rvas):
    """rva -> [(function, file:line), ...], innermost inlined frame first."""
    rvas = sorted(rvas)
    if not rvas: return {}
    tool = os.environ.get("LLVM_SYMBOLIZER", r"C:\Program Files\LLVM\bin\llvm-symbolizer.exe")
    p = subprocess.run([tool, "--obj=" + exe, "--relative-address", "--output-style=JSON", "--inlines"],
                       input="\n".join(hex(r) for r in rvas) + "\n", capture_output=True, text=True, encoding="utf-8", errors="replace")
    out = {}
    for r, l in zip(rvas, p.stdout.splitlines()):
        out[r] = [(f["FunctionName"] or "?", f"{os.path.basename(f['FileName'].replace(chr(92), '/'))}:{f['Line']}") for f in json.loads(l).get("Symbol", [])]
    return out

def text_range(exe):
    """[start, end) of .text as RVAs, from the PE header: a stack word outside it is data."""
    b = open(exe, "rb").read(4096); u = lambda o, n: int.from_bytes(b[o:o + n], "little")
    pe = u(0x3C, 4); sec = pe + 24 + u(pe + 20, 2)
    for i in range(u(pe + 6, 2)):
        o = sec + 40 * i
        if b[o:o + 6] == b".text\0": return u(o + 12, 4), u(o + 12, 4) + u(o + 8, 4)
    return 0, 1 << 32

def report(a):
    d = json.load(open(a.file))
    base, size, n = d["base"], d["size"], len(d["samples"])
    mods = d["mods"]; starts = [m[0] for m in mods]
    def mod(x):
        i = bisect.bisect_right(starts, x) - 1
        return os.path.basename(mods[i][2]) if i >= 0 and x < mods[i][0] + mods[i][1] else "?"
    inexe = lambda x: base <= x < base + size
    lo, hi = text_range(d["exe"])
    d["samples"] = [(r, [x for x in st if lo <= x - base < hi]) for r, st in d["samples"]]
    need = {r - base for r, st in d["samples"] if inexe(r)} | {x - base - 1 for r, st in d["samples"] for x in st[:4 if a.grep else 1]}
    sym = symbolize(d["exe"], need)
    M, SELF, OUTER, LINE, EXT = (collections.Counter() for _ in range(5))
    for r, st in d["samples"]:
        m = mod(r); M[m] += 1
        if inexe(r):
            fr = sym.get(r - base) or [("?", "?")]
            SELF[fr[0][0]] += 1; OUTER[fr[-1][0]] += 1
            LINE[" < ".join(f"{f[:40]} {l}" for f, l in fr[:3])] += 1
        else:
            fr = sym.get(st[0] - base - 1) if st else None
            who = " < ".join(f"{f[:44]} {l}" for f, l in fr[:2]) if fr else "?"
            EXT[f"{m:22} from {who}"] += 1; OUTER["[" + m + "]"] += 1
    if a.grep:   # every sample whose own frames or first 4 stack words match, by the path up
        P = collections.Counter()
        for r_, st in d["samples"]:
            own = [f"{f[:50]} {l}" for f, l in sym.get(r_ - base, [])] if inexe(r_) else [mod(r_)]
            up = [f"{f[:50]} {l}" for x in st[:4] for f, l in sym.get(x - base - 1, [])]
            if any(a.grep in x for x in own + up): P[" < ".join((own + up)[:6])] += 1
        print(f"{100 * sum(P.values()) / n:.1f}% of samples touch {a.grep!r}")
        for k, v in P.most_common(a.lines): print(f"  {100 * v / n:5.2f}%  {k}")
        return
    print(f"{n} samples, thread {d['tid']}, {100 * d['cpu_share']:.0f}% of a core")
    for title, c in (("module", M), ("function, inlined callees folded in", OUTER), ("innermost function", SELF), ("outside the exe, by caller", EXT), ("line", LINE)):
        print(f"\n-- by {title}")
        for k, v in c.most_common(a.lines): print(f"  {100 * v / n:5.1f}%  {k}")

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
sp = ap.add_subparsers(dest="cmd", required=True)
r = sp.add_parser("record"); r.add_argument("pid", type=int); r.add_argument("out"); r.add_argument("--seconds", type=float, default=30); r.add_argument("--marker", default="DrawThread"); r.add_argument("--tid", type=int, default=0)
r = sp.add_parser("report"); r.add_argument("file"); r.add_argument("--lines", type=int, default=40); r.add_argument("--grep", help="only samples touching this function or file:line, with their callers")
if __name__ == "__main__":
    a = ap.parse_args()
    record(a) if a.cmd == "record" else report(a)
