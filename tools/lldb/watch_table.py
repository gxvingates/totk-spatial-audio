"""LLDB: find who fills a positional panner's gain table (panner+0x18 -> rows of 6 floats)."""
import os
import struct
import time

import lldb

GHIDRA_BASE = 0x7100000000
PANNER = 0x71009C67B8
PAN_VTABLE = 0x71042F57A0
OUT = r"C:\Tools\totk-re\watch_table.txt"


def wait_stop(proc, listener, timeout):
    end = time.time() + timeout
    ev = lldb.SBEvent()
    while time.time() < end:
        if listener.WaitForEvent(1, ev) and lldb.SBProcess.EventIsProcessEvent(ev):
            st = lldb.SBProcess.GetStateFromEvent(ev)
            if st == lldb.eStateStopped:
                return True
            if st in (lldb.eStateExited, lldb.eStateDetached, lldb.eStateCrashed):
                return False
    return False


def rd(p, a, n):
    e = lldb.SBError()
    b = p.ReadMemory(a, n, e)
    return b if e.Success() else None


def u64(p, a):
    b = rd(p, a, 8)
    return struct.unpack("<Q", b)[0] if b else 0


def __lldb_init_module(debugger, _d):
    base = int(os.environ["TOTK_MAIN_BASE"], 16)
    to_rt = lambda g: base + (g - GHIDRA_BASE)
    to_gh = lambda r: GHIDRA_BASE + (r - base) if base <= r < base + 0x5000000 else r
    debugger.SetAsync(True)
    f = open(OUT, "w")
    w = lambda m: (print(m), f.write(m + "\n"), f.flush())
    t = debugger.CreateTarget("")
    lis = debugger.GetListener()
    err = lldb.SBError()
    p = t.ConnectRemote(lis, "connect://127.0.0.1:6543", "gdb-remote", err)
    if not err.Success():
        w("connect failed " + str(err))
        return
    wait_stop(p, lis, 10)
    if p.GetState() != lldb.eStateStopped:
        p.Stop()
        wait_stop(p, lis, 10)
    bp = t.BreakpointCreateByAddress(to_rt(PANNER))
    pans = []
    for _ in range(300):
        p.Continue()
        if not wait_stop(p, lis, 30):
            break
        fr = p.GetSelectedThread().GetFrameAtIndex(0)
        if fr.GetPC() != to_rt(PANNER):
            continue
        snd = fr.FindRegister("x0").GetValueAsUnsigned()
        pan = u64(p, snd + 0x148)
        if pan and u64(p, pan) == to_rt(PAN_VTABLE) and pan not in pans:
            pans.append(pan)
            w(f"panner {pan:#x} sound {snd:#x} table18={u64(p, pan + 0x18):#x} table40={u64(p, pan + 0x40):#x}")
            if len(pans) >= 3:
                break
    t.BreakpointDelete(bp.GetID())
    writers = {}
    for pan in pans:
        tbl = u64(p, pan + 0x18)
        if not tbl:
            continue
        wp = t.WatchAddress(tbl, 8, False, True, err)
        if not err.Success():
            w(f"watch failed {tbl:#x}: {err}")
            continue
        for _ in range(4):
            p.Continue()
            if not wait_stop(p, lis, 30):
                w(f"no write to table {tbl:#x} in 30 s")
                break
            th = p.GetSelectedThread()
            fr = [to_gh(th.GetFrameAtIndex(k).GetPC()) for k in range(min(th.GetNumFrames(), 10))]
            row = struct.unpack("<6f", rd(p, tbl, 24) or b"\0" * 24)
            regs = {r: th.GetFrameAtIndex(0).FindRegister(r).GetValueAsUnsigned() for r in ("x0", "x1", "x2", "x19", "x20")}
            w(f"WRITE tbl={tbl:#x} frames={[hex(x) for x in fr]} row={['%.3f' % v for v in row]} regs={ {k: hex(v) for k, v in regs.items()} }")
            writers[fr[0]] = writers.get(fr[0], 0) + 1
        t.DeleteWatchpoint(wp.GetID())
    w("writers: " + ", ".join(f"{k:#x}:{v}" for k, v in writers.items()))
    p.Detach()
    f.close()
