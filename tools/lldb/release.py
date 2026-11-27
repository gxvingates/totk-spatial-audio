"""LLDB: attach to Eden's GDB stub and detach right away so the game runs freely."""
import time

import lldb


def __lldb_init_module(debugger, _d):
    debugger.SetAsync(True)
    t = debugger.CreateTarget("")
    err = lldb.SBError()
    p = t.ConnectRemote(debugger.GetListener(), "connect://127.0.0.1:6543", "gdb-remote", err)
    print("connected" if err.Success() else "connect failed: " + str(err))
    time.sleep(1)
    p.Continue()
    time.sleep(1)
    p.Detach(False)
    print("released")
