// Decompiles the functions at the given addresses, plus their direct callers.
// Args: <addr[+addr...]> <out.c>
// @category TotKSpatial

import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import java.io.PrintWriter;
import java.util.*;

public class DecompileAt extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        String out = a.length > 1 ? a[1] : "decomp.c";
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        Set<Function> done = new LinkedHashSet<>();
        try (PrintWriter w = new PrintWriter(out)) {
            for (String s : a[0].split("\\+")) {
                Address addr = toAddr(Long.parseUnsignedLong(s.trim(), 16));
                Function f = getFunctionContaining(addr);
                if (f == null) { w.println("// no function at " + s); continue; }
                emit(di, w, f, "target", done);
                for (Function c : f.getCallingFunctions(monitor)) {
                    emit(di, w, c, "caller of " + f.getName(), done);
                }
            }
        }
        println("decompiled " + done.size() + " functions -> " + out);
    }

    private void emit(DecompInterface di, PrintWriter w, Function f, String why, Set<Function> done) {
        if (!done.add(f)) return;
        DecompileResults r = di.decompileFunction(f, 120, monitor);
        w.printf("%n// ===== %s @ %s (%s) =====%n", f.getName(), f.getEntryPoint(), why);
        w.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// failed: " + r.getErrorMessage());
    }
}
