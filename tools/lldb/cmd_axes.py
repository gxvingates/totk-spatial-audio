# At the merge point 0x7100a5ce9c: entry=x27, listener matrix=x24, E=[fp-0x88..], L=[fp-0xd8..].
# Compute listener-local = R^T (E - L) for nearby (Link-ish) emitters to learn the forward axis.
import math
SITE = 0x7100A5CE9C
bp = t.BreakpointCreateByAddress(to_rt(SITE))
n = 0
for _ in range(60):
    if not run_until_stop(30) or n >= 12:
        break
    f0 = p.GetSelectedThread().GetFrameAtIndex(0)
    if f0.GetPC() != to_rt(SITE):
        continue
    fp = f0.FindRegister("x29").GetValueAsUnsigned()
    x24 = f0.FindRegister("x24").GetValueAsUnsigned()
    x27 = f0.FindRegister("x27").GetValueAsUnsigned()
    E = f32s(fp - 0x88, 3)
    L = f32s(fp - 0xD8, 3)
    M = f32s(x24, 12)
    R = [[M[0], M[1], M[2]], [M[4], M[5], M[6]], [M[8], M[9], M[10]]]
    d = [E[i] - L[i] for i in range(3)]
    loc = [sum(R[r][c] * d[r] for r in range(3)) for c in range(3)]  # R^T d
    dist = math.sqrt(sum(x * x for x in d))
    n += 1
    w(f"entry={x27:#x} dist={dist:.2f} local=({loc[0]:+.2f},{loc[1]:+.2f},{loc[2]:+.2f}) "
      f"Mpos=({M[3]:.1f},{M[7]:.1f},{M[11]:.1f}) L=({L[0]:.1f},{L[1]:.1f},{L[2]:.1f}) E=({E[0]:.1f},{E[1]:.1f},{E[2]:.1f})")
t.BreakpointDelete(bp.GetID())
