"""LLDB: at TotK's per-sound panner (71009c67b8, x0 = sound), inspect positional sounds' panner
objects (sound+0x148): vtable, virtual +0x10 target, and float fields over time."""
import os
import struct
import time

import lldb

GHIDRA_BASE = 0x7100000000
PANNER = 0x71009C67B8
OUT = r"C:\Tools\totk-re\probe_panner.txt"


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


def rd(proc, a, n):
    e = lldb.SBError()
    b = proc.ReadMemory(a, n, e)
    return b if e.Success() else None


def u64(proc, a):
    b = rd(proc, a, 8)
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
    wait_stop(p, lis, 30)
    bp = t.BreakpointCreateByAddress(to_rt(PANNER))
    tracked = {}
    hits = 0
    t_end = time.time() + 240
    while time.time() < t_end and hits < 400:
        p.Continue()
        if not wait_stop(p, lis, 60):
            break
        fr = p.GetSelectedThread().GetFrameAtIndex(0)
        if fr.GetPC() != to_rt(PANNER):
            continue
        hits += 1
        snd = fr.FindRegister("x0").GetValueAsUnsigned()
        pan = u64(p, snd + 0x148)
        if not pan:
            continue
        vt = u64(p, pan)
        v2 = u64(p, vt + 0x10)
        nch = struct.unpack("<H", rd(p, snd + 0xC2, 2) or b"\0\0")[0]
        if pan not in tracked:
            tracked[pan] = 0
            w(f"NEW sound={snd:#x} panner={pan:#x} vtable={to_gh(vt):#x} vfunc+0x10={to_gh(v2):#x} channels={nch}")
        tracked[pan] += 1
        if tracked[pan] <= 6 and len(tracked) <= 4:
            raw = rd(p, pan, 0x140) or b""
            fl = struct.unpack(f"<{len(raw)//4}f", raw)
            w(f"  pan={pan:#x} t={time.time():.1f} floats=" +
              " ".join(f"{i*4:x}:{v:.3f}" for i, v in enumerate(fl) if 1e-4 < abs(v) < 1e5))
    t.BreakpointDelete(bp.GetID())
    w(f"hits={hits} positional panners={len(tracked)}")
    p.Detach()
    f.close()
