// Prints the instruction listing between two addresses. Args: <start+end> <out.txt>
// @category TotKSpatial

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Instruction;
import java.io.PrintWriter;

public class Disasm extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        String[] r = a[0].split("\\+");
        Address s = toAddr(Long.parseUnsignedLong(r[0], 16));
        Address e = toAddr(Long.parseUnsignedLong(r[1], 16));
        try (PrintWriter w = new PrintWriter(a[1])) {
            for (Instruction i = getInstructionAt(s); i != null && i.getAddress().compareTo(e) <= 0; i = i.getNext()) {
                w.printf("%s  %s%n", i.getAddress(), i);
            }
        }
    }
}
