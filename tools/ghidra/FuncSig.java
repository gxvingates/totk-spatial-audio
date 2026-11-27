// Register-agnostic function fingerprints.
// mode "dump":  args "dump" "<addr[+addr]>#<out.txt>"  -> one line per function: tokens
// mode "match": args "match" "<sigfile>#<out.txt>"      -> best matching functions per signature
// A token is the mnemonic plus any scalar immediates (registers ignored).
// @category TotKSpatial

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.scalar.Scalar;
import java.io.*;
import java.nio.file.*;
import java.util.*;

public class FuncSig extends GhidraScript {
    static final int N = 400;

    List<String> tokens(Function f) {
        List<String> t = new ArrayList<>();
        InstructionIterator it = currentProgram.getListing().getInstructions(f.getBody(), true);
        while (it.hasNext() && t.size() < N) {
            Instruction ins = it.next();
            StringBuilder sb = new StringBuilder(ins.getMnemonicString());
            String m = ins.getMnemonicString();
            boolean branch = m.equals("bl") || m.equals("b") || m.startsWith("b.") || m.startsWith("cb") || m.startsWith("tb") || m.equals("adrp") || m.equals("adr");
            if (!branch) {
                for (int i = 0; i < ins.getNumOperands(); i++)
                    for (Object o : ins.getOpObjects(i))
                        if (o instanceof Scalar s) sb.append(':').append(Long.toHexString(s.getUnsignedValue()));
            }
            t.add(sb.toString());
        }
        return t;
    }

    static double lcsRatio(List<String> a, List<String> b) {
        int n = a.size(), m = b.size();
        int[] prev = new int[m + 1], cur = new int[m + 1];
        for (int i = 1; i <= n; i++) {
            for (int j = 1; j <= m; j++)
                cur[j] = a.get(i - 1).equals(b.get(j - 1)) ? prev[j - 1] + 1 : Math.max(prev[j], cur[j - 1]);
            int[] tmp = prev; prev = cur; cur = tmp;
        }
        return 2.0 * prev[m] / (n + m);
    }

    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        String[] so = a[1].split("#");
        try (PrintWriter w = new PrintWriter(so[1])) {
            if (a[0].equals("dump")) {
                for (String s : so[0].split("\\+")) {
                    Function f = getFunctionContaining(toAddr(Long.parseUnsignedLong(s, 16)));
                    w.println(s + "\t" + String.join(" ", tokens(f)));
                }
                return;
            }
            List<String> lines = Files.readAllLines(Paths.get(so[0]));
            Map<String, List<String>> sigs = new LinkedHashMap<>();
            for (String l : lines) {
                String[] p = l.split("\t");
                sigs.put(p[0], Arrays.asList(p[1].split(" ")));
            }
            Map<String, TreeMap<Double, String>> best = new HashMap<>();
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                if (monitor.isCancelled()) break;
                long size = f.getBody().getNumAddresses();
                List<String> t = null;
                for (var e : sigs.entrySet()) {
                    int sn = e.getValue().size();
                    if (size < sn * 4 * 0.6 || size > sn * 4 * 2.5 && sn < N) continue;
                    if (t == null) t = tokens(f);
                    double r = lcsRatio(e.getValue(), t);
                    TreeMap<Double, String> tm = best.computeIfAbsent(e.getKey(), k -> new TreeMap<>());
                    tm.put(r, f.getEntryPoint() + " size=" + size);
                    if (tm.size() > 5) tm.pollFirstEntry();
                }
            }
            for (var e : best.entrySet()) {
                w.println("== signature " + e.getKey());
                for (var m : e.getValue().descendingMap().entrySet())
                    w.printf("   %.3f  %s%n", m.getKey(), m.getValue());
            }
        }
    }
}
