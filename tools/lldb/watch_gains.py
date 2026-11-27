"""LLDB driver: find who writes TotK's per-channel 5.1 gains (channel object + 0x1f8).

Usage (inside lldb):  command script import watch_gains.py
Env: TOTK_MAIN_BASE = runtime load address of `main` (hex), from Eden's log.
Ghidra addresses assume main at 0x7100000000.
"""
import os
import struct
import time

import lldb

GHIDRA_BASE = 0x7100000000
APPLY_GAINS = 0x710095A160  # FUN_710095a160(float vol, long src, long* dst): applies obj+0x1f8 gains
OUT = r"C:\Tools\totk-re\watch_gains.txt"


def log(f, msg):
    print(msg)
    f.write(msg + "\n")
    f.flush()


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


def rd(proc, addr, size):
    err = lldb.SBError()
    data = proc.ReadMemory(addr, size, err)
    return data if err.Success() else None


def u64(proc, a):
    b = rd(proc, a, 8)
    return struct.unpack("<Q", b)[0] if b else None


def u32(proc, a):
    b = rd(proc, a, 4)
    return struct.unpack("<I", b)[0] if b else None


def __lldb_init_module(debugger, _dict):
    base = int(os.environ["TOTK_MAIN_BASE"], 16)
    to_rt = lambda g: base + (g - GHIDRA_BASE)
    to_gh = lambda r: GHIDRA_BASE + (r - base)
    debugger.SetAsync(True)
    f = open(OUT, "w")
    target = debugger.CreateTarget("")
    listener = debugger.GetListener()
    err = lldb.SBError()
    proc = target.ConnectRemote(listener, "connect://127.0.0.1:6543", "gdb-remote", err)
    if not err.Success():
        log(f, "connect failed: " + str(err))
        return
    wait_stop(proc, listener, 30)
    log(f, f"connected, state={proc.GetState()} main base={base:#x}")

    bp = target.BreakpointCreateByAddress(to_rt(APPLY_GAINS))
    objs = []
    for attempt in range(40):
        proc.Continue()
        if not wait_stop(proc, listener, 120):
            log(f, "timed out waiting for gain applier")
            break
        th = proc.GetSelectedThread()
        fr = th.GetFrameAtIndex(0)
        if fr.GetPC() != to_rt(APPLY_GAINS):
            continue
        src = fr.FindRegister("x0").GetValueAsUnsigned()  # float vol is in s0, so x0 = object
        count = u32(proc, src + 0x100) or 0
        node = u64(proc, src + 0xF8)
        delta = struct.unpack("<i", rd(proc, src + 0x104, 4) or b"\0\0\0\0")[0]
        for i in range(min(count, 6)):
            if not node:
                break
            obj = node - delta
            gains = struct.unpack("<6f", rd(proc, obj + 0x1F8, 24) or b"\0" * 24)
            log(f, f"src={src:#x} ch{i} obj={obj:#x} gains={['%.3f' % g for g in gains]}")
            objs.append(obj)
            node = u64(proc, node + 8)
        if len(objs) >= 4:
            break
    target.BreakpointDelete(bp.GetID())
    if not objs:
        log(f, "no channel objects found")
        proc.Detach()
        return

    seen = {}
    for obj in objs[:4]:
        wp = target.WatchAddress(obj + 0x1F8, 8, False, True, err)
        if not err.Success():
            log(f, f"watchpoint failed on {obj:#x}: {err}")
            continue
        for hit in range(3):
            proc.Continue()
            if not wait_stop(proc, listener, 60):
                log(f, f"no write to {obj:#x}+0x1f8 within 60 s")
                break
            th = proc.GetSelectedThread()
            pcs = []
            for k in range(min(th.GetNumFrames(), 8)):
                pcs.append(to_gh(th.GetFrameAtIndex(k).GetPC()))
            lr = th.GetFrameAtIndex(0).FindRegister("x30").GetValueAsUnsigned()
            key = pcs[0]
            seen[key] = seen.get(key, 0) + 1
            gains = struct.unpack("<6f", rd(proc, obj + 0x1F8, 24) or b"\0" * 24)
            log(f, f"WRITE obj={obj:#x} pc={pcs[0]:#x} lr={to_gh(lr):#x} frames={[hex(p) for p in pcs]} "
                   f"gains={['%.3f' % g for g in gains]}")
        target.DeleteWatchpoint(wp.GetID())
    log(f, "writer PCs (ghidra addr -> hits): " + ", ".join(f"{k:#x}:{v}" for k, v in seen.items()))
    proc.Detach()
    f.close()
