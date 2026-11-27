// Finds where an address is stored as a pointer in memory (e.g. vtable slots), then finds code
// that references those vtable starts (constructors that install the vtable).
// Args: <hex target> <out.txt>
// @category TotKSpatial

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.Reference;
import java.io.PrintWriter;

public class FindPtrRefs extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        long target = Long.parseUnsignedLong(a[0], 16);
        byte[] pat = new byte[8];
        for (int i = 0; i < 8; i++) pat[i] = (byte) (target >>> (8 * i));
        Memory mem = currentProgram.getMemory();
        try (PrintWriter w = new PrintWriter(a.length > 1 ? a[1] : "ptrrefs.txt")) {
            for (MemoryBlock b : mem.getBlocks()) {
                if (b.isExecute() || !b.isInitialized()) continue;
                Address cur = b.getStart();
                while (cur != null && cur.compareTo(b.getEnd()) <= 0) {
                    Address hit = mem.findBytes(cur, b.getEnd(), pat, null, true, monitor);
                    if (hit == null) break;
                    w.printf("slot %s in %s%n", hit, b.getName());
                    // Walk back over consecutive code pointers to the probable vtable start.
                    Address start = hit;
                    for (int i = 0; i < 64; i++) {
                        Address prev = start.subtract(8);
                        long v = mem.getLong(prev);
                        Address pa = toAddr(v);
                        MemoryBlock pb = mem.getBlock(pa);
                        if (pb == null || !pb.isExecute()) break;
                        start = prev;
                    }
                    w.printf("  vtable start ~ %s (slot index %d)%n", start, hit.subtract(start) / 8);
                    for (Address cand = start.subtract(16); cand.compareTo(start) <= 0; cand = cand.add(8)) {
                        for (Reference r : getReferencesTo(cand)) {
                            Function f = getFunctionContaining(r.getFromAddress());
                            w.printf("  ref to %s from %s in %s%n", cand, r.getFromAddress(),
                                     f == null ? "?" : f.getName() + "@" + f.getEntryPoint());
                        }
                    }
                    cur = hit.add(8);
                }
            }
        }
    }
}
