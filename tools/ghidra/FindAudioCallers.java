// Lists every function in the current program that calls an nn::audio SDK function, with the
// callee names, as CSV. Run headless on TotK's `main` after auto-analysis:
//   analyzeHeadless <proj> <name> -process main -noanalysis \
//     -scriptPath tools/ghidra -postScript FindAudioCallers.java <out.csv>
// @category TotKSpatial

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.PrintWriter;
import java.util.*;

public class FindAudioCallers extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        String out = args.length > 0 ? args[0] : "audio_callers.csv";

        FunctionManager fm = currentProgram.getFunctionManager();
        // caller entry -> set of nn::audio callee names
        Map<Function, TreeSet<String>> callers = new TreeMap<>(
            Comparator.comparing(Function::getEntryPoint));
        int targets = 0;

        for (Function f : fm.getFunctions(true)) {
            if (!isAudioApi(f)) continue;
            targets++;
            for (Function thunk : allThunksOf(f)) {
                for (Function caller : thunk.getCallingFunctions(monitor)) {
                    if (isAudioApi(caller)) continue;
                    callers.computeIfAbsent(caller, k -> new TreeSet<>()).add(pretty(f));
                }
            }
        }
        for (Function f : fm.getExternalFunctions()) {
            if (!isAudioApi(f)) continue;
            targets++;
            for (Function thunk : allThunksOf(f)) {
                for (Function caller : thunk.getCallingFunctions(monitor)) {
                    if (isAudioApi(caller) || caller.isThunk()) continue;
                    callers.computeIfAbsent(caller, k -> new TreeSet<>()).add(pretty(f));
                }
            }
        }

        try (PrintWriter w = new PrintWriter(out)) {
            w.println("caller_addr,caller_name,callee_count,callees");
            for (var e : callers.entrySet()) {
                Function c = e.getKey();
                w.printf("%s,%s,%d,\"%s\"%n", c.getEntryPoint(), c.getName(),
                         e.getValue().size(), String.join(";", e.getValue()));
            }
        }
        println("nn::audio functions found: " + targets + ", callers: " + callers.size()
                + " -> " + out);
    }

    private static boolean isAudioApi(Function f) {
        String n = f.getName(true);
        String raw = f.getSymbol().getName();
        // Imports are named "<EXTERNAL>::nn::audio::X" by the Switch loader.
        return n.contains("nn::audio::") || raw.contains("2nn5audio");
    }

    private static String pretty(Function f) {
        return f.getName(true).replace(',', ' ');
    }

    private List<Function> allThunksOf(Function f) {
        List<Function> res = new ArrayList<>();
        res.add(f);
        Address[] thunks = f.getFunctionThunkAddresses(true);
        if (thunks != null) {
            for (Address a : thunks) {
                Function t = currentProgram.getFunctionManager().getFunctionAt(a);
                if (t != null) res.add(t);
            }
        }
        return res;
    }
}
