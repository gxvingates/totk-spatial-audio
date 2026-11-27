"""Long-lived LLDB session on Eden's GDB stub.

1. Connect and continue the guest (Eden suspends it at launch until a debugger continues).
2. Stay attached; poll for C:\\Tools\\totk-re\\go.txt.
3. When it appears: sample positional panners at 71009c67b8, then watch their gain tables
   (panner+0x18 and +0x40) for writes and log the writing code and its registers.
4. Continue the guest again and stay attached until C:\\Tools\\totk-re\\stop.txt appears.
"""
import os
import struct
import time

import lldb

ROOT = r"C:\Tools\totk-re"
GHIDRA_BASE = 0x7100000000
PANNER = 0x71009C67B8
PAN_VTABLE = 0x71042F57A0


def __lldb_init_module(debugger, _d):
    base = int(open(os.path.join(ROOT, "main_base.txt")).read().strip(), 16)
    to_rt = lambda g: base + (g - GHIDRA_BASE)
    to_gh = lambda r: GHIDRA_BASE + (r - base) if base <= r < base + 0x5000000 else r
    out = open(os.path.join(ROOT, "session.txt"), "w")

    def w(m):
        out.write(time.strftime("%H:%M:%S ") + m + "\n")
        out.flush()

    debugger.SetAsync(True)
    t = debugger.CreateTarget("")
    lis = debugger.GetListener()
    err = lldb.SBError()
    p = t.ConnectRemote(lis, "connect://127.0.0.1:6543", "gdb-remote", err)
    if not err.Success():
        w("connect failed: " + str(err))
        return

    def wait_state(want, timeout):
        end = time.time() + timeout
        ev = lldb.SBEvent()
        while time.time() < end:
            if p.GetState() in want:
                return True
            lis.WaitForEvent(1, ev)
        return p.GetState() in want

    def rd(a, n):
        e = lldb.SBError()
        b = p.ReadMemory(a, n, e)
        return b if e.Success() else None

    def u64(a):
        b = rd(a, 8)
        return struct.unpack("<Q", b)[0] if b else 0

    def run_until_stop(timeout):
        p.Continue()
        return wait_state({lldb.eStateStopped}, timeout) and p.GetState() == lldb.eStateStopped

    wait_state({lldb.eStateStopped}, 10)
    w(f"connected, state={p.GetState()}, main base={base:#x}; continuing guest")
    p.Continue()
    wait_state({lldb.eStateRunning}, 5)
    w(f"state after continue={p.GetState()}")

    go = os.path.join(ROOT, "go.txt")
    while not os.path.exists(go):
        time.sleep(1)
    os.remove(go)
    w("go: interrupting")
    p.Stop()
    wait_state({lldb.eStateStopped}, 10)

    bp = t.BreakpointCreateByAddress(to_rt(PANNER))
    pans = {}
    t_end = time.time() + 60
    while time.time() < t_end and len(pans) < 6:
        if not run_until_stop(20):
            break
        fr = p.GetSelectedThread().GetFrameAtIndex(0)
        if fr.GetPC() != to_rt(PANNER):
            continue
        snd = fr.FindRegister("x0").GetValueAsUnsigned()
        pan = u64(snd + 0x148)
        if not pan or pan in pans:
            continue
        vt = u64(pan)
        pans[pan] = snd
        w(f"panner {pan:#x} vtable={to_gh(vt):#x} sound={snd:#x} t18={u64(pan+0x18):#x} t40={u64(pan+0x40):#x} "
          f"n18={struct.unpack('<I', rd(pan+0x10, 4) or b'0000')[0]} xf={struct.unpack('<2f', rd(pan+0x70, 8) or bytes(8))}")
    t.BreakpointDelete(bp.GetID())

    writers = {}
    for pan, snd in list(pans.items())[:4]:
        for off in (0x18, 0x40):
            tbl = u64(pan + off)
            if not tbl:
                continue
            wp = t.WatchAddress(tbl, 8, False, True, err)
            if not err.Success():
                w(f"watch failed {tbl:#x}: {err}")
                continue
            for _ in range(3):
                if not run_until_stop(15):
                    w(f"no write to panner {pan:#x}+{off:#x} table in 15 s")
                    p.Stop()
                    wait_state({lldb.eStateStopped}, 10)
                    break
                th = p.GetSelectedThread()
                fr = [to_gh(th.GetFrameAtIndex(k).GetPC()) for k in range(min(th.GetNumFrames(), 10))]
                f0 = th.GetFrameAtIndex(0)
                regs = {r: hex(f0.FindRegister(r).GetValueAsUnsigned()) for r in ("x0", "x1", "x2", "x3", "x19", "x20", "x21")}
                vregs = {r: f0.FindRegister(r).GetValue() for r in ("s0", "s1", "s2", "s8", "s9", "s10")}
                row = struct.unpack("<6f", rd(tbl, 24) or bytes(24))
                w(f"WRITE pan={pan:#x}+{off:#x} frames={[hex(x) for x in fr]} row={['%.3f' % v for v in row]} regs={regs} fp={vregs}")
                writers[fr[0]] = writers.get(fr[0], 0) + 1
            t.DeleteWatchpoint(wp.GetID())
    w("writers: " + ", ".join(f"{k:#x}:{v}" for k, v in writers.items()))

    p.Continue()
    w("probe done; guest continued, staying attached")
    stop = os.path.join(ROOT, "stop.txt")
    while not os.path.exists(stop):
        time.sleep(1)
    os.remove(stop)
    p.Detach()
    w("detached")
    out.close()
