#!/usr/bin/env python3
"""What does the SECOND tile replay do that the first did not?

The title renders its scene into two 640-wide EDRAM tiles by recording one command buffer
and running it once per tile under a different bin select. Our renderer keeps both tiles
at their true screen position, so one pass could cover the whole width -- but only if the
second replay carries nothing except the repeated draws. This tool answers that from whole
frames dumped by CZ_PM4_STREAM_DUMP (runtime/gpu/pm4.cpp), instead of from a trace that
prints a chosen subset of opcodes.

For every dumped frame it prints:
  * the ring-level skeleton: bin selects, indirect buffers, and what each one executed;
  * for every buffer run more than once, the packets whose EXECUTION differs between the
    runs (predicated differently, or a body that changed), and the side effects (stores,
    events, waits, interrupts, swaps) each run performs;
  * the registers that differ between the end of the first run and the end of the second --
    the state a skipped second run would leave wrong for whatever follows.

Usage: pm4_tile_replay_diff.py <stream dump> [--frames N] [--verbose]
"""
import argparse
import collections
import struct

OP = {0x10: "NOP", 0x21: "REG_RMW", 0x22: "DRAW_INDX", 0x23: "VIZ_QUERY", 0x26: "WAIT_IDLE",
      0x27: "IM_LOAD", 0x2B: "IM_LOAD_IMM", 0x2D: "SET_CONSTANT", 0x2F: "LOAD_ALU",
      0x36: "DRAW_INDX_2", 0x37: "IB_PFD", 0x3B: "INVALIDATE", 0x3C: "WAIT_REG_MEM",
      0x3D: "MEM_WRITE", 0x3E: "REG_TO_MEM", 0x3F: "IB", 0x45: "COND_WRITE",
      0x46: "EVENT_WRITE", 0x48: "ME_INIT", 0x50: "SET_BIN_MASK", 0x51: "SET_BIN_SELECT",
      0x54: "INTERRUPT", 0x55: "SET_CONST2", 0x56: "SET_SHADER_CONST", 0x58: "EVENT_WRITE_SHD",
      0x59: "EVENT_WRITE_CFL", 0x5A: "EVENT_WRITE_EXT", 0x5E: "CONTEXT_UPDATE",
      0x60: "BIN_MASK_LO", 0x61: "BIN_MASK_HI", 0x62: "BIN_SELECT_LO", 0x63: "BIN_SELECT_HI",
      0x64: "XE_SWAP"}
DRAWS = (0x22, 0x36)
# Anything the guest or a later packet can OBSERVE outside the register file.
SIDE = {0x21, 0x3C, 0x3D, 0x3E, 0x45, 0x46, 0x54, 0x58, 0x59, 0x5A, 0x64}
REG = {0x2000: "RB_SURFACE_INFO", 0x2001: "RB_COLOR_INFO", 0x2002: "RB_DEPTH_INFO",
       0x200E: "SCREEN_SCISSOR_TL", 0x200F: "SCREEN_SCISSOR_BR", 0x2080: "WINDOW_OFFSET",
       0x2081: "WINDOW_SCISSOR_TL", 0x2082: "WINDOW_SCISSOR_BR", 0x2208: "RB_MODECONTROL",
       0x2318: "RB_COPY_CONTROL", 0x2319: "RB_COPY_DEST_BASE", 0x231A: "RB_COPY_DEST_PITCH",
       0x231B: "RB_COPY_DEST_INFO", 0x231D: "RB_DEPTH_CLEAR", 0x231E: "RB_COLOR_CLEAR",
       0x21F9: "VGT_EVENT_INITIATOR"}


class Packet:
    __slots__ = ("frame", "depth", "skipped", "va", "header", "body", "mem")

    def __init__(self, frame, depth, skipped, va, header, body):
        self.frame, self.depth, self.skipped = frame, depth, skipped
        self.va, self.header, self.body, self.mem = va, header, body, None

    @property
    def op(self):
        return (self.header >> 8) & 0x7F if (self.header >> 30) == 3 else None

    @property
    def name(self):
        t = self.header >> 30
        return OP.get(self.op, "OP%02X" % self.op) if t == 3 else "TYPE%d" % t


def read(path):
    """Yield (kind, payload) in stream order; a torn tail record ends the stream."""
    data = open(path, "rb").read()
    pos, end = 0, len(data)
    while pos + 4 <= end:
        tag = data[pos:pos + 4]
        if tag == b"PKT0":
            if pos + 24 > end:
                return
            frame, dep, va, header, n = struct.unpack_from("<5I", data, pos + 4)
            if pos + 24 + n * 4 > end:
                return
            yield "pkt", Packet(frame, dep & 0xFF, bool(dep & 0x100), va, header,
                                data[pos + 24:pos + 24 + n * 4])
            pos += 24 + n * 4
        elif tag == b"MEM0":
            _, n = struct.unpack_from("<2I", data, pos + 4)
            yield "mem", data[pos + 12:pos + 12 + n * 4]
            pos += 12 + n * 4
        elif tag == b"REG0":
            addr, after, n = struct.unpack_from("<3I", data, pos + 4)
            if pos + 16 + n * 4 > end:
                return
            yield "reg", (addr, after, data[pos + 16:pos + 16 + n * 4])
            pos += 16 + n * 4
        else:
            raise SystemExit("bad record tag %r at byte %d" % (tag, pos))


def words(b):
    return struct.unpack("<%dI" % (len(b) // 4), b)


class Run:
    """One ring-level execution of one indirect buffer."""

    def __init__(self, addr, select, before):
        self.addr, self.select, self.before = addr, select, before
        self.after, self.packets = None, []

    def executed(self):
        return [p for p in self.packets if not p.skipped]


def reg_name(r):
    return "%04X %s" % (r, REG.get(r, ""))


def describe(p):
    w = words(p.body)
    return "%-15s va=%08X %s%s" % (p.name, p.va, " ".join("%08X" % x for x in w[:6]),
                                   " ..." if len(w) > 6 else "")


def report(frame, skeleton, verbose):
    print("\n==== frame %d" % frame)
    runs = [x for k, x in skeleton if k == "run"]
    by_addr = collections.defaultdict(list)
    for kind, x in skeleton:
        if kind == "run":
            ex = x.executed()
            ops = collections.Counter(p.name for p in ex)
            side = {k: v for k, v in ops.items() if any(OP.get(s) == k for s in SIDE)}
            print("  IB %08X select=%016X packets %6d (skipped %d) draws %5d side %s%s" % (
                x.addr, x.select, len(x.packets), len(x.packets) - len(ex),
                sum(p.op in DRAWS for p in ex), side or "-",
                "   <- replay" if by_addr[x.addr] else ""))
            by_addr[x.addr].append(x)
        elif verbose or x.op in (0x51, 0x62, 0x63, 0x54, 0x64, 0x3C):
            print("  ring %s%s" % (describe(x), "  SKIPPED" if x.skipped else ""))
    total = sum(p.op in DRAWS for r in runs for p in r.executed())
    repeated = sum(p.op in DRAWS for rs in by_addr.values() for r in rs[1:] for p in r.executed())
    print("  -- %d draws, %d in repeated buffers (%.1f%%)" %
          (total, repeated, 100.0 * repeated / max(total, 1)))
    for addr, rs in by_addr.items():
        if len(rs) < 2:
            continue
        a, b = rs[0], rs[1]
        diffs = []
        if len(a.packets) != len(b.packets):
            print("  !! %08X: %d packets then %d" % (addr, len(a.packets), len(b.packets)))
        for p, q in zip(a.packets, b.packets):
            if p.va != q.va or p.header != q.header:
                print("  !! %08X: the runs walk different packets from %08X / %08X" %
                      (addr, p.va, q.va))
                break
            if p.skipped != q.skipped or p.body != q.body or p.mem != q.mem:
                diffs.append((p, q))
        print("  IB %08X: %d of %d packets differ between the replays" %
              (addr, len(diffs), len(a.packets)))
        for p, q in diffs[:400 if verbose else 40]:
            why = "first only" if q.skipped and not p.skipped else \
                  "second only" if p.skipped and not q.skipped else \
                  "body changed" if p.body != q.body else "memory changed"
            print("     %-12s %s" % (why, describe(q if p.skipped else p)))
        for tag, r in (("first", a), ("second", b)):
            for p in [p for p in r.executed() if p.op in SIDE][:60 if verbose else 12]:
                print("     side/%-6s %s" % (tag, describe(p)))
        if a.after and b.after:
            wa, wb = words(a.after), words(b.after)
            out = [i for i in range(len(wa)) if wa[i] != wb[i]]
            print("     registers different after the second run: %d" % len(out))
            for i in out[:40]:
                print("        %-26s first %08X  second %08X" % (reg_name(i), wa[i], wb[i]))
        if a.before and b.before:
            wa, wb = words(a.before), words(b.before)
            print("     registers different at entry: %d" %
                  sum(1 for i in range(len(wa)) if wa[i] != wb[i]))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dump")
    ap.add_argument("--frames", type=int, default=0, help="stop after N frames")
    ap.add_argument("--verbose", action="store_true")
    args = ap.parse_args()
    select, skeleton, current, last, before, seen = ~0 & (2**64 - 1), [], None, None, None, 0
    for kind, x in read(args.dump):
        if kind == "reg":
            addr, after, regs = x
            if after:
                if current:
                    current.after = regs
                current = None
            else:
                # A walk held at a WAIT re-enters the same buffer on the next tick: that is
                # a resume, not a replay, and it carries on filling the same run.
                resumed = (skeleton and skeleton[-1][0] == "run" and
                           skeleton[-1][1].addr == addr and skeleton[-1][1].stalled)
                if resumed:
                    current = skeleton[-1][1]
                    current.stalled = False
                else:
                    current = Run(addr, select, regs)
                    current.stalled = False
                    skeleton.append(("run", current))
            continue
        if kind == "mem":
            if last is not None:
                last.mem = x
            continue
        p = last = x
        if not p.skipped and p.op in (0x62, 0x63) and p.body:
            v = words(p.body)[0]
            select = (select & 0xFFFFFFFF00000000) | v if p.op == 0x62 else \
                     (select & 0xFFFFFFFF) | (v << 32)
        if p.depth and current is not None:
            # The walk records a held WAIT once per tick; keep the last attempt only.
            if current.packets and current.packets[-1].va == p.va and p.op == 0x3C:
                current.packets.pop()
            current.packets.append(p)
            current.stalled = p.op == 0x3C
        elif p.depth == 0:
            if p.op in (0x37, 0x3F):
                pass
            else:
                skeleton.append(("pkt", p))
        if p.op == 0x64:
            report(p.frame, skeleton, args.verbose)
            skeleton, current = [], None
            seen += 1
            if args.frames and seen >= args.frames:
                return


if __name__ == "__main__":
    main()
