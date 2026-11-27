// Mode "dump": print hex bytes for <addr:len[+addr:len...]>.
// Mode "find": search for hex patterns (with ?? wildcards per byte) given as <hex[+hex...]>.
// Args: <mode> <spec> <out.txt>   (spec and out packed as "spec#out" in arg 2 to survive cmd)
// @category TotKSpatial

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import java.io.PrintWriter;

public class Bytes extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        String mode = a[0];
        String[] so = a[1].split("#");
        try (PrintWriter w = new PrintWriter(so[1])) {
            for (String item : so[0].split("\\+")) {
                if (mode.equals("dump")) {
                    String[] al = item.split(":");
                    Address addr = toAddr(Long.parseUnsignedLong(al[0], 16));
                    byte[] b = getBytes(addr, Integer.parseInt(al[1]));
                    StringBuilder sb = new StringBuilder();
                    for (byte x : b) sb.append(String.format("%02x", x));
                    w.println(al[0] + " " + sb);
                } else {
                    int n = item.length() / 2;
                    byte[] pat = new byte[n], mask = new byte[n];
                    for (int i = 0; i < n; i++) {
                        String h = item.substring(2 * i, 2 * i + 2);
                        if (h.equals("??")) { pat[i] = 0; mask[i] = 0; }
                        else { pat[i] = (byte) Integer.parseInt(h, 16); mask[i] = (byte) 0xff; }
                    }
                    Address cur = currentProgram.getMinAddress();
                    int hits = 0;
                    while (cur != null && hits < 8) {
                        Address f = currentProgram.getMemory().findBytes(cur, pat, mask, true, monitor);
                        if (f == null) break;
                        w.println(item.substring(0, 16) + "... at " + f);
                        hits++;
                        cur = f.add(1);
                    }
                    if (hits == 0) w.println(item.substring(0, 16) + "... NOT FOUND");
                }
            }
        }
    }
}
