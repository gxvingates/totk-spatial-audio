# Link: at 0x7100a5ce84 (per emitter point), which register/stack slot holds the entry pointer that
# 0x7100a5d6d4 later writes (x19 - 8 there)?
A = 0x7100A5CE84
B = 0x7100A5D6D4
bpa = t.BreakpointCreateByAddress(to_rt(A))
bpb = t.BreakpointCreateByAddress(to_rt(B))
last_a = None
found = {}
nb = 0
for _ in range(120):
    if not run_until_stop(30) or nb >= 10:
        break
    f0 = p.GetSelectedThread().GetFrameAtIndex(0)
    pc = f0.GetPC()
    if pc == to_rt(A):
        sp = f0.FindRegister("sp").GetValueAsUnsigned()
        fp = f0.FindRegister("x29").GetValueAsUnsigned()
        regs_a = {f"x{i}": f0.FindRegister(f"x{i}").GetValueAsUnsigned() for i in range(29)}
        stack = {}
        raw = rd(sp, 0x300) or b""
        for off in range(0, len(raw) - 7, 8):
            stack[f"sp+{off:#x}"] = struct.unpack_from("<Q", raw, off)[0]
        last_a = (regs_a, stack, fp - sp)
    elif pc == to_rt(B) and last_a:
        nb += 1
        e = f0.FindRegister("x19").GetValueAsUnsigned() - 8
        regs_a, stack, fpoff = last_a
        hits = [k for k, v in regs_a.items() if v in (e, e + 8)] + [k for k, v in stack.items() if v in (e, e + 8)]
        # also: slots holding a pointer to an array that contains e
        for k, v in list(regs_a.items()) + list(stack.items()):
            if 0x80000000 <= v < 0x2200000000:
                arr = rd(v, 0x40) or b""
                for j in range(0, len(arr) - 7, 8):
                    if struct.unpack_from("<Q", arr, j)[0] == e:
                        hits.append(f"*({k}+{j:#x})")
        for h in hits:
            found[h] = found.get(h, 0) + 1
        w(f"B entry={e:#x} fp-sp={fpoff:#x} linked-by={hits}")
t.BreakpointDelete(bpa.GetID())
t.BreakpointDelete(bpb.GetID())
w("consistent links: " + ", ".join(f"{k}:{v}" for k, v in sorted(found.items(), key=lambda kv: -kv[1])[:12]))
