// For each address: the instruction there, the containing/preceding function, the memory block,
// and (optionally) creates a function at the start of the enclosing code run and decompiles it.
// Args: <addr[+addr...]> <out.txt>
// @category TotKSpatial

import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.MemoryBlock;
import java.io.PrintWriter;

public class WhatAt extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        try (PrintWriter w = new PrintWriter(a.length > 1 ? a[1] : "whatat.txt")) {
            for (String s : a[0].split("\\+")) {
                Address addr = toAddr(Long.parseUnsignedLong(s.trim(), 16));
                MemoryBlock b = getMemoryBlock(addr);
                Instruction ins = getInstructionAt(addr);
                if (ins == null && b != null && b.isExecute()) { disassemble(addr); ins = getInstructionAt(addr); }
                Function f = getFunctionContaining(addr);
                Function before = getFunctionBefore(addr);
                w.printf("== %s block=%s ins=%s containing=%s before=%s%n", addr,
                         b == null ? "none" : b.getName(), ins,
                         f == null ? "none" : f.getName() + "@" + f.getEntryPoint(),
                         before == null ? "none" : before.getName() + "@" + before.getEntryPoint() + " body=" + before.getBody().getMaxAddress());
                if (f == null && ins != null) {
                    // Walk back to the start of this code run (previous instruction is a return/branch-free gap).
                    Address start = addr;
                    for (int i = 0; i < 4096; i++) {
                        Instruction prev = getInstructionBefore(start);
                        if (prev == null || getFunctionContaining(prev.getAddress()) != null) break;
                        String m = prev.getMnemonicString();
                        if (m.equals("ret") || prev.getAddress().add(prev.getLength()).compareTo(start) != 0) break;
                        start = prev.getAddress();
                    }
                    w.println("   creating function at " + start);
                    new CreateFunctionCmd(start).applyTo(currentProgram, monitor);
                    f = getFunctionContaining(addr);
                }
                if (f != null) {
                    DecompileResults r = di.decompileFunction(f, 120, monitor);
                    w.printf("// ===== %s @ %s =====%n", f.getName(), f.getEntryPoint());
                    w.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// failed: " + r.getErrorMessage());
                }
            }
        }
    }
}
