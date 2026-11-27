# Who computes the contributor entries (distance at +0x8, angle bins at +0x28)? Watch entry+0x8.
CALC = 0x71009C8390
bp = t.BreakpointCreateByAddress(to_rt(CALC))
ents = []
for _ in range(40):
    if not run_until_stop(40) or len(ents) >= 2:
        break
    fr = p.GetSelectedThread().GetFrameAtIndex(0)
    if fr.GetPC() != to_rt(CALC):
        continue
    lst = fr.FindRegister("x1").GetValueAsUnsigned()
    n = u32(lst)
    arr = u64(lst + 8)
    for i in range(n):
        e = u64(arr + 8 * i)
        b0 = rd(e, 1)
        d = f32s(e + 8, 1)[0]
        if b0 and b0[0] & 1 and 0.3 < d < 1000 and e not in ents:
            ents.append(e)
            w(f"entry {e:#x} dist={d:.3f} mask28={u64(e+0x28):#x} bins={[round(x,3) for x in f32s(e+0x30, 8)]}")
t.BreakpointDelete(bp.GetID())
writers = {}
for e in ents:
    wp = t.WatchAddress(e + 8, 4, False, True, err)
    if not err.Success():
        w(f"watch failed {e:#x}")
        continue
    for _ in range(3):
        if not run_until_stop(20):
            w(f"no write to {e:#x}+8")
            break
        th = p.GetSelectedThread()
        f0 = th.GetFrameAtIndex(0)
        fs = frames(th, 12)
        r = regs(f0, ["x0", "x1", "x2", "x3", "x4", "x5", "x19", "x20", "x21", "x22", "x23"])
        v = {n: f0.FindRegister(n).GetValue() for n in ["s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "s12", "s13"]}
        w(f"WRITE e={e:#x} dist={f32s(e+8,1)[0]:.3f} frames={[hex(x) for x in fs]} regs={ {k: hex(x) for k, x in r.items()} } fp={v}")
        writers[fs[0]] = writers.get(fs[0], 0) + 1
    t.DeleteWatchpoint(wp.GetID())
w("entry writers: " + ", ".join(f"{k:#x}:{n}" for k, n in writers.items()))
