// Finds instruction windows matching a sequence of regexes (one per instruction, '~'-separated)
// across the whole program. Args: "<re1~re2~...>#<out.txt>"
// @category TotKSpatial

import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import java.io.PrintWriter;
import java.util.*;
import java.util.regex.Pattern;

public class SeqFind extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] so = getScriptArgs()[0].split("#");
        String[] parts = java.nio.file.Files.readAllLines(java.nio.file.Paths.get(so[0])).stream().filter(l -> !l.isBlank()).toArray(String[]::new);
        Pattern[] pats = new Pattern[parts.length];
        for (int i = 0; i < parts.length; i++) pats[i] = Pattern.compile(parts[i]);
        Deque<Instruction> win = new ArrayDeque<>();
        int hits = 0;
        try (PrintWriter w = new PrintWriter(so[1])) {
            InstructionIterator it = currentProgram.getListing().getInstructions(true);
            while (it.hasNext() && hits < 20) {
                win.addLast(it.next());
                if (win.size() > pats.length) win.removeFirst();
                if (win.size() < pats.length) continue;
                int i = 0;
                boolean ok = true;
                for (Instruction ins : win) {
                    if (!pats[i++].matcher(ins.toString()).find()) { ok = false; break; }
                }
                if (ok) {
                    Instruction first = win.peekFirst();
                    Function f = getFunctionContaining(first.getAddress());
                    w.println(first.getAddress() + " in " + (f == null ? "?" : f.getName()));
                    for (Instruction ins : win) w.println("    " + ins.getAddress() + "  " + ins);
                    hits++;
                }
            }
            w.println("hits: " + hits);
        }
    }
}
