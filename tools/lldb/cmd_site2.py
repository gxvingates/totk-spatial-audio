# At the entry-distance store (0x7100a5d6d4): are E and L still on the stack, and is the listener
# matrix pointer reachable (register or stack slot)?
import math
SITE = 0x7100A5D6D4
LISTENER = None
bp = t.BreakpointCreateByAddress(to_rt(SITE))
n = 0
for _ in range(30):
    if not run_until_stop(30) or n >= 6:
        break
    th = p.GetSelectedThread()
    f0 = th.GetFrameAtIndex(0)
    if f0.GetPC() != to_rt(SITE):
        continue
    n += 1
    fp = f0.FindRegister("x29").GetValueAsUnsigned()
    sp = f0.FindRegister("sp").GetValueAsUnsigned()
    x19 = f0.FindRegister("x19").GetValueAsUnsigned()
    s0 = float(f0.FindRegister("s0").GetValue())
    E = f32s(fp - 0x58, 3)
    L = f32s(fp - 0xA8, 3)
    # listener matrix candidates: any register / stack slot pointing at a 3x4 whose translation == L
    cands = []
    for i in range(29):
        r = f0.FindRegister(f"x{i}").GetValueAsUnsigned()
        if r >= 0x80000000:
            m = f32s(r, 12)
            if all(math.isfinite(v) for v in m) and math.dist((m[3], m[7], m[11]), L) < 1e-3:
                cands.append(f"x{i}")
    raw = rd(sp, 0x200) or b""
    for off in range(0, len(raw) - 7, 8):
        q = struct.unpack_from("<Q", raw, off)[0]
        if 0x80000000 <= q < 0x2200000000:
            m = f32s(q, 12)
            if all(math.isfinite(v) for v in m) and math.dist((m[3], m[7], m[11]), L) < 1e-3:
                cands.append(f"[sp+{off:#x}]={q:#x}")
    w(f"hit{n} entry={x19-8:#x} s0(dist)={s0:.3f} |E-L|={math.dist(E, L):.3f} E=({E[0]:.2f},{E[1]:.2f},{E[2]:.2f}) "
      f"L=({L[0]:.2f},{L[1]:.2f},{L[2]:.2f}) listener-matrix={cands}")
t.BreakpointDelete(bp.GetID())
