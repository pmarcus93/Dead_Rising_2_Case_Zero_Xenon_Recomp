"""Per-thread CPU of a running process, plus the CPU every other process took, over a window.
Usage: python threadcpu.py <exe name or pid> [delay s] [window s]
Answers 'who is keeping all twelve CPUs busy'. Thread names come from GetThreadDescription; an
unnamed thread shows its start address relative to the exe."""
import ctypes as C, sys, time, subprocess
from ctypes import wintypes as W
k = C.WinDLL("kernel32", use_last_error=True); nt = C.WinDLL("ntdll")
class TE(C.Structure):
    _fields_ = [("size", W.DWORD), ("u", W.DWORD), ("tid", W.DWORD), ("pid", W.DWORD), ("pri", W.LONG), ("d", W.LONG), ("f", W.DWORD)]
class PE(C.Structure):
    _fields_ = [("size", W.DWORD), ("u", W.DWORD), ("pid", W.DWORD), ("heap", C.c_void_p), ("mod", W.DWORD), ("threads", W.DWORD),
                ("ppid", W.DWORD), ("pri", W.LONG), ("f", W.DWORD), ("name", C.c_char * 260)]
k.CreateToolhelp32Snapshot.restype = W.HANDLE; k.OpenThread.restype = W.HANDLE; k.OpenProcess.restype = W.HANDLE
k.GetThreadTimes.argtypes = k.GetProcessTimes.argtypes = [W.HANDLE] + [C.c_void_p] * 4
k.CloseHandle.argtypes = [W.HANDLE]
k.GetThreadDescription.argtypes = [W.HANDLE, C.POINTER(C.c_wchar_p)]
k.Thread32First.argtypes = k.Thread32Next.argtypes = k.Process32First.argtypes = k.Process32Next.argtypes = [W.HANDLE, C.c_void_p]
nt.NtQueryInformationThread.argtypes = [W.HANDLE, C.c_int, C.c_void_p, W.ULONG, C.c_void_p]
def times(fn, h):
    a = [W.FILETIME() for _ in range(4)]
    if not fn(h, *[C.byref(x) for x in a]): return None
    v = [(x.dwHighDateTime << 32 | x.dwLowDateTime) / 1e7 for x in a]
    return v[2], v[3]
def procs():
    s = k.CreateToolhelp32Snapshot(2, 0); e = PE(); e.size = C.sizeof(e); out = {}; ok = k.Process32First(s, C.byref(e))
    while ok:
        out[e.pid] = e.name.decode(errors="replace"); ok = k.Process32Next(s, C.byref(e))
    k.CloseHandle(s); return out
def threads(pid):
    s = k.CreateToolhelp32Snapshot(4, 0); e = TE(); e.size = C.sizeof(e); out = []; ok = k.Thread32First(s, C.byref(e))
    while ok:
        if e.pid == pid: out.append((e.tid, e.pri))
        ok = k.Thread32Next(s, C.byref(e))
    k.CloseHandle(s); return out
def snap(pid):
    t = {}
    for tid, pri in threads(pid):
        h = k.OpenThread(0x0840, False, tid) or k.OpenThread(0x0800, False, tid)
        if not h: continue
        n = C.c_wchar_p(); k.GetThreadDescription(h, C.byref(n)); st = C.c_uint64(0)
        nt.NtQueryInformationThread(h, 9, C.byref(st), 8, None)
        t[tid] = (n.value or f"start {st.value:x}", pri, times(k.GetThreadTimes, h)); k.CloseHandle(h)
    return t
def psnap():
    out = {}
    for pid, name in procs().items():
        h = k.OpenProcess(0x1000, False, pid)
        if h:
            v = times(k.GetProcessTimes, h); k.CloseHandle(h)
            if v: out[pid] = (name, sum(v))
    return out
arg = sys.argv[1]; delay = float(sys.argv[2]) if len(sys.argv) > 2 else 0; win = float(sys.argv[3]) if len(sys.argv) > 3 else 10
time.sleep(delay)
pid = int(arg) if arg.isdigit() else next((p for p, n in procs().items() if n.lower() == arg.lower()), None)
if not pid: sys.exit("no such process")
a, pa, t0 = snap(pid), psnap(), time.time(); time.sleep(win); b, pb, dt = snap(pid), psnap(), time.time() - t0
rows = []
for tid, (n, pri, v) in b.items():
    if tid in a and v and a[tid][2]:
        u, s = (v[1] - a[tid][2][1]) / dt, (v[0] - a[tid][2][0]) / dt
        rows.append((u + s, u, s, n, pri, tid))
rows.sort(reverse=True)
print(f"pid {pid}: {sum(r[0] for r in rows):.2f} cores in {len(rows)} threads over {dt:.1f} s")
for r in rows[:22]: print(f"  {r[0]:5.2f} cores (user {r[1]:.2f} kernel {r[2]:.2f}) pri {r[4]:3d} tid {r[5]:6d} {r[3]}")
o = sorted(((v[1] - pa[p][1]) / dt, v[0], p) for p, v in pb.items() if p in pa and p != pid)[::-1][:8]
print("other processes: " + ", ".join(f"{n}({p}) {c:.2f}" for c, n, p in o if c > .01))
