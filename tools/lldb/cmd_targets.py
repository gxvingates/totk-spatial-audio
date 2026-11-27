# Who writes the target gain rows that FUN_71009b314c smooths toward? (param_3 = x1)
SMOOTH = 0x71009B314C
bp = t.BreakpointCreateByAddress(to_rt(SMOOTH))
targets = {}
for _ in range(60):
    if not run_until_stop(10):
        break
    fr = p.GetSelectedThread().GetFrameAtIndex(0)
    if fr.GetPC() != to_rt(SMOOTH):
        continue
    tgt = fr.FindRegister("x1").GetValueAsUnsigned()
    if tgt in targets:
        continue
    lst = u64(tgt + 8)
    row = u64(lst + 8) if lst else 0
    targets[tgt] = row
    w(f"target {tgt:#x} nch={u32(tgt+0x74)} list={lst:#x} row0={row:#x} row0vals={['%.3f' % v for v in f32s(row, 6)] if row else None} "
      f"t58={['%.3f' % v for v in f32s(tgt+0x58, 4)]}")
    if len(targets) >= 4:
        break
t.BreakpointDelete(bp.GetID())

writers = {}
for tgt, row in targets.items():
    if not row:
        continue
    wp = t.WatchAddress(row, 8, False, True, err)
    if not err.Success():
        w(f"watch failed {row:#x}")
        continue
    for _ in range(3):
        if not run_until_stop(12):
            w(f"no write to row {row:#x}")
            break
        th = p.GetSelectedThread()
        f0 = th.GetFrameAtIndex(0)
        fs = frames(th, 12)
        r = regs(f0, ["x0", "x1", "x2", "x3", "x4", "x19", "x20", "x21", "x22"])
        v = {n: f0.FindRegister(n).GetValue() for n in ["s0", "s1", "s2", "s3", "s4", "s5", "s8", "s9", "s10", "s11"]}
        w(f"WRITE row={row:#x} frames={[hex(x) for x in fs]} vals={['%.3f' % x for x in f32s(row, 6)]} "
          f"regs={ {k: hex(x) for k, x in r.items()} } fp={v}")
        writers[fs[0]] = writers.get(fs[0], 0) + 1
    t.DeleteWatchpoint(wp.GetID())
w("target-row writers: " + ", ".join(f"{k:#x}:{n}" for k, n in writers.items()))
