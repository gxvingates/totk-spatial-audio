# At the emitter/listener distance calc (0x7100a5ce84): dump listener matrix (x24), emitter pos,
# and which registers point at a 3x4 matrix whose translation equals the emitter position.
import math
SITE = 0x7100A5CE84
bp = t.BreakpointCreateByAddress(to_rt(SITE))
seen = 0
for _ in range(30):
    if not run_until_stop(30) or seen >= 8:
        break
    th = p.GetSelectedThread()
    f0 = th.GetFrameAtIndex(0)
    if f0.GetPC() != to_rt(SITE):
        continue
    seen += 1
    x24 = f0.FindRegister("x24").GetValueAsUnsigned()
    fp = f0.FindRegister("x29").GetValueAsUnsigned()
    L = f32s(x24, 12)
    E = f32s(fp - 0x88, 3)
    lpos = (L[3], L[7], L[11])
    hits = []
    for i in range(29):
        r = f0.FindRegister(f"x{i}").GetValueAsUnsigned()
        if r < 0x80000000:
            continue
        m = f32s(r, 12)
        if all(math.isfinite(v) for v in m) and math.dist((m[3], m[7], m[11]), E) < 1e-3:
            hits.append(f"x{i}={r:#x}")
        # one level of indirection, e.g. object -> +0x38 -> matrix
        for off in (0x30, 0x38, 0x40):
            q = u64(r + off)
            if 0x80000000 <= q < 0x2200000000:
                m = f32s(q, 12)
                if all(math.isfinite(v) for v in m) and math.dist((m[3], m[7], m[11]), E) < 1e-3:
                    hits.append(f"*(x{i}+{off:#x})={q:#x}")
    rot = [[round(L[r * 4 + c], 3) for c in range(3)] for r in range(3)]
    w(f"hit{seen} listener x24={x24:#x} pos=({lpos[0]:.2f},{lpos[1]:.2f},{lpos[2]:.2f}) rot={rot} "
      f"emitter=({E[0]:.2f},{E[1]:.2f},{E[2]:.2f}) dist={math.dist(E, lpos):.3f} emitter-matrix-regs={hits}")
t.BreakpointDelete(bp.GetID())
