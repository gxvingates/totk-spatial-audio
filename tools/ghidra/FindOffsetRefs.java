// Lists instructions that use a given immediate offset, grouped by function, and flags
// functions that also call __atomic_store / __atomic_load.
// Args: <hex offset> <out.txt>
// @category TotKSpatial

import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.symbol.Reference;
import java.io.PrintWriter;
import java.util.*;

public class FindOffsetRefs extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        long off = Long.parseLong(a[0], 16);
        String out = a.length > 1 ? a[1] : "offset_refs.txt";
        Map<Function, List<String>> hits = new LinkedHashMap<>();
        InstructionIterator it = currentProgram.getListing().getInstructions(true);
        while (it.hasNext() && !monitor.isCancelled()) {
            Instruction ins = it.next();
            boolean match = false;
            for (int i = 0; i < ins.getNumOperands() && !match; i++) {
                for (Object o : ins.getOpObjects(i)) {
                    if (o instanceof Scalar s && s.getUnsignedValue() == off) { match = true; break; }
                }
            }
            if (!match) continue;
            Function f = getFunctionContaining(ins.getAddress());
            if (f == null) continue;
            hits.computeIfAbsent(f, k -> new ArrayList<>()).add(ins.getAddress() + "  " + ins);
        }
        try (PrintWriter w = new PrintWriter(out)) {
            for (var e : hits.entrySet()) {
                Function f = e.getKey();
                Set<String> atomics = new TreeSet<>();
                for (Function c : f.getCalledFunctions(monitor)) {
                    String n = c.getName(true);
                    if (n.contains("atomic") || n.contains("Atomic")) atomics.add(c.getName());
                }
                boolean store = e.getValue().stream().anyMatch(s -> s.matches(".*\\s(str|stp|stur|add)\\b.*"));
                w.printf("%s %s  stores/addr=%s  atomics=%s%n", f.getEntryPoint(), f.getName(), store, atomics);
                for (String s : e.getValue()) w.println("    " + s);
            }
        }
        println("functions using 0x" + Long.toHexString(off) + ": " + hits.size() + " -> " + out);
    }
}
