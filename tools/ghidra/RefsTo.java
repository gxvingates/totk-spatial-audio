// Lists code references to each given address (and up to 0x10 before it, for vtable bases).
// Args: <addr[+addr...]> <out.txt>
// @category TotKSpatial

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;
import java.io.PrintWriter;

public class RefsTo extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        try (PrintWriter w = new PrintWriter(a.length > 1 ? a[1] : "refsto.txt")) {
            for (String s : a[0].split("\\+")) {
                Address t = toAddr(Long.parseUnsignedLong(s.trim(), 16));
                for (Address c = t.subtract(0x10); c.compareTo(t) <= 0; c = c.add(8)) {
                    for (Reference r : getReferencesTo(c)) {
                        Function f = getFunctionContaining(r.getFromAddress());
                        w.printf("%s <- %s %s in %s%n", c, r.getFromAddress(), r.getReferenceType(),
                                 f == null ? "?" : f.getName() + "@" + f.getEntryPoint());
                    }
                }
            }
        }
    }
}
