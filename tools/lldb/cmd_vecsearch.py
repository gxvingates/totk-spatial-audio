# Find emitter (E) and listener (L) vec3s: |E - L| should track the entry's +0x8 distance.
import math
CALC = 0x71009C8390
AUDIO_GLOBAL = 0x710455F190  # PTR_DAT: address of the audio system singleton pointer

def vec3s(base_addr, size, tag, out):
    raw = rd(base_addr, size)
    if not raw:
        return
    n = len(raw) // 4
    fl = struct.unpack(f"<{n}f", raw)
    for j in range(n - 2):
        v = fl[j:j + 3]
        if all(math.isfinite(x) and abs(x) < 20000 for x in v) and sum(abs(x) for x in v) > 1.0:
            out.append((f"{tag}+{j*4:#x}", base_addr + 4 * j, v))

def ptrs(base_addr, size):
    raw = rd(base_addr, size) or b""
    res = []
    for j in range(0, len(raw) - 7, 8):
        q = struct.unpack_from("<Q", raw, j)[0]
        if 0x2000000000 <= q < 0x2200000000 or 0x80000000 <= q < 0x100000000:
            res.append((j, q))
    return res

def collect(root, size, tag, depth):
    out = []
    vec3s(root, size, tag, out)
    if depth:
        for off, q in ptrs(root, size)[:48]:
            vec3s(q, 0x180, f"{tag}->{off:#x}", out)
            if depth > 1:
                for off2, q2 in ptrs(q, 0x100)[:16]:
                    vec3s(q2, 0x100, f"{tag}->{off:#x}->{off2:#x}", out)
    return out

g = u64(to_rt(AUDIO_GLOBAL))
S = u64(g)
w(f"audio singleton ptr-var={g:#x} singleton={S:#x}")
bp = t.BreakpointCreateByAddress(to_rt(CALC))
samples = []
for _ in range(60):
    if not run_until_stop(40) or len(samples) >= 3:
        break
    fr = p.GetSelectedThread().GetFrameAtIndex(0)
    if fr.GetPC() != to_rt(CALC):
        continue
    obj = fr.FindRegister("x0").GetValueAsUnsigned()
    lst = fr.FindRegister("x1").GetValueAsUnsigned()
    n = u32(lst)
    arr = u64(lst + 8)
    ent = None
    for i in range(n):
        e = u64(arr + 8 * i)
        d = f32s(e + 8, 1)[0]
        if rd(e, 1) and rd(e, 1)[0] & 1 and 0.5 < d < 500:
            ent = (e, d)
            break
    if not ent:
        continue
    E = collect(obj, 0x200, "obj", 2)
    L = collect(S, 0x400, "S", 2)
    samples.append((obj, ent[1], E, L))
    w(f"sample obj={obj:#x} dist={ent[1]:.3f} E-cands={len(E)} L-cands={len(L)}")
t.BreakpointDelete(bp.GetID())

# Score pairs that match the distance in every sample of the same obj.
from collections import defaultdict
score = defaultdict(list)
for obj, dist, E, L in samples:
    Lv = [(tag, v) for tag, _, v in L]
    for etag, _, ev in E:
        for ltag, lv in Lv:
            d = math.dist(ev, lv)
            if abs(d - dist) < 0.02 * max(1.0, dist):
                score[(etag, ltag)].append((round(dist, 3), tuple(round(x, 2) for x in ev), tuple(round(x, 2) for x in lv)))
best = sorted(score.items(), key=lambda kv: -len(kv[1]))[:15]
for (etag, ltag), hits in best:
    w(f"MATCH x{len(hits)} E={etag} L={ltag} {hits[:3]}")
w(f"done: {len(samples)} samples")
