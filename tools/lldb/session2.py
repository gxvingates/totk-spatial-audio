"""Interactive LLDB session on Eden's GDB stub, driven by command files.

Drop Python into C:\\Tools\\totk-re\\cmd.py; it runs with helpers in scope, then the guest is
continued and cmd.py is deleted. Output goes to session2.txt. Create stop.txt to detach.

Helpers: p (process), t (target), w(msg), rd(a,n), u64(a), u32(a), f32s(a,n), to_rt(ghidra),
to_gh(runtime), stop_guest(), run_until_stop(timeout) -> bool, frames(th, n), regs(frame, names).
"""
import os
import struct
import time
import traceback

import lldb

ROOT = r"C:\Tools\totk-re"
GHIDRA_BASE = 0x7100000000


def __lldb_init_module(debugger, _d):
    base = int(open(os.path.join(ROOT, "main_base.txt")).read().strip(), 16)
    out = open(os.path.join(ROOT, "session2.txt"), "a")

    def w(m):
        out.write(time.strftime("%H:%M:%S ") + str(m) + "\n")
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

    env = dict(
        p=p, t=t, lldb=lldb, struct=struct, time=time, w=w, rd=rd,
        u64=lambda a: struct.unpack("<Q", rd(a, 8) or bytes(8))[0],
        u32=lambda a: struct.unpack("<I", rd(a, 4) or bytes(4))[0],
        f32s=lambda a, n: struct.unpack(f"<{n}f", rd(a, 4 * n) or bytes(4 * n)),
        to_rt=lambda g: base + (g - GHIDRA_BASE),
        to_gh=lambda r: GHIDRA_BASE + (r - base) if base <= r < base + 0x5000000 else r,
        err=err,
    )

    def stop_guest():
        if p.GetState() != lldb.eStateStopped:
            p.Stop()
            wait_state({lldb.eStateStopped}, 10)

    def run_until_stop(timeout):
        p.Continue()
        ok = wait_state({lldb.eStateStopped}, timeout) and p.GetState() == lldb.eStateStopped
        if not ok:
            stop_guest()
        return ok

    def frames(th, n=10):
        return [env["to_gh"](th.GetFrameAtIndex(k).GetPC()) for k in range(min(th.GetNumFrames(), n))]

    def regs(fr, names):
        return {r: fr.FindRegister(r).GetValueAsUnsigned() for r in names}

    env.update(stop_guest=stop_guest, run_until_stop=run_until_stop, frames=frames, regs=regs)

    wait_state({lldb.eStateStopped}, 5)
    if p.GetState() == lldb.eStateStopped:
        p.Continue()
    w(f"session2 connected, base={base:#x}, state={p.GetState()}")

    cmd = os.path.join(ROOT, "cmd.py")
    stop = os.path.join(ROOT, "stop.txt")
    while not os.path.exists(stop):
        if os.path.exists(cmd):
            code = open(cmd).read()
            os.remove(cmd)
            w("---- running cmd")
            try:
                stop_guest()
                exec(code, env)
            except Exception:
                w(traceback.format_exc())
            for bp_id in [b.GetID() for b in t.breakpoint_iter()]:
                t.BreakpointDelete(bp_id)
            t.DeleteAllWatchpoints()
            if p.GetState() == lldb.eStateStopped:
                p.Continue()
            w("---- cmd done, guest continued")
        time.sleep(0.5)
    os.remove(stop)
    stop_guest()
    p.Continue()
    time.sleep(0.5)
    p.Detach()
    w("detached")
