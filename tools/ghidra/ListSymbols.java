// Prints symbols whose name matches a regex: name, type, address, namespace.
// Args: <regex> <out.txt>
// @category TotKSpatial

import ghidra.app.script.GhidraScript;
import ghidra.program.model.symbol.*;
import java.io.PrintWriter;
import java.util.regex.Pattern;

public class ListSymbols extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        Pattern p = Pattern.compile(a.length > 0 ? a[0] : "(?i)audio");
        String out = a.length > 1 ? a[1] : "symbols.txt";
        int n = 0;
        try (PrintWriter w = new PrintWriter(out)) {
            SymbolIterator it = currentProgram.getSymbolTable().getAllSymbols(true);
            while (it.hasNext() && !monitor.isCancelled()) {
                Symbol s = it.next();
                String full = s.getName(true);
                if (!p.matcher(full).find()) continue;
                w.printf("%s\t%s\t%s\t%s%n", s.getAddress(), s.getSymbolType(),
                         s.isExternal() ? "EXT" : "", full);
                n++;
            }
        }
        println("matched " + n + " symbols -> " + out);
    }
}
