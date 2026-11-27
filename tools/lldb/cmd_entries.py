# Dump the contributor entries FUN_71009c8390(sound3d, int* list) works from, over several frames.
import math
CALCS = [0x71009C8390, 0x71009CB698, 0x71009CC50C]
bps = [t.BreakpointCreateByAddress(to_rt(c)) for c in CALCS]
seen = {}
for _ in range(80):
    if not run_until_stop(60):
        break
    fr = p.GetSelectedThread().GetFrameAtIndex(0)
    if fr.GetPC() not in [to_rt(c) for c in CALCS]:
        continue
    obj = fr.FindRegister("x0").GetValueAsUnsigned()
    lst = fr.FindRegister("x1").GetValueAsUnsigned()
    n = u32(lst)
    arr = u64(lst + 8)
    k = seen.get(obj, 0)
    if k >= 5 or len(seen) > 3 and obj not in seen:
        if all(v >= 5 for v in seen.values()) and len(seen) >= 3:
            break
        continue
    seen[obj] = k + 1
    for i in range(min(n, 3)):
        e = u64(arr + 8 * i)
        fl = f32s(e, 32)
        trip = []
        for j in range(0, 29):
            a, b, c = fl[j], fl[j + 1], fl[j + 2]
            if all(abs(x) < 1e5 for x in (a, b, c)):
                nrm = math.sqrt(a * a + b * b + c * c)
                if 0.97 < nrm < 1.03 and min(abs(a), abs(b), abs(c)) < 0.99:
                    trip.append(f"unit@{j*4:#x}=({a:.3f},{b:.3f},{c:.3f})")
        w(f"fn={to_gh(fr.GetPC()):#x} obj={obj:#x} frame{k} entries={n} e{i}={e:#x} bytes0-7={rd(e, 8).hex() if rd(e, 8) else None} "
          f"floats={' '.join(f'{j*4:x}:{v:.3f}' for j, v in enumerate(fl) if 1e-4 < abs(v) < 1e5)} {' '.join(trip)}")


