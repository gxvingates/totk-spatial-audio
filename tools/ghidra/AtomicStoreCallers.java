// For every function that calls __atomic_store, list its callers and whether each caller
// computes "x + 0x1f8" (add with #0x1f8). Args: <out.txt>
// @category TotKSpatial

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.scalar.Scalar;
import java.io.PrintWriter;
import java.util.*;

public class AtomicStoreCallers extends GhidraScript {
    private boolean usesOffset(Function f, long off) {
        InstructionIterator it = currentProgram.getListing().getInstructions(f.getBody(), true);
        while (it.hasNext()) {
            Instruction ins = it.next();
            for (int i = 0; i < ins.getNumOperands(); i++)
                for (Object o : ins.getOpObjects(i))
                    if (o instanceof Scalar s && s.getUnsignedValue() == off) return true;
        }
        return false;
    }

    @Override
    protected void run() throws Exception {
        String out = getScriptArgs().length > 0 ? getScriptArgs()[0] : "atomic_store.txt";
        List<Function> stores = new ArrayList<>();
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            if (f.getName().contains("__atomic_") && !f.getName().contains("load")) stores.add(f);
        }
        for (Function f : currentProgram.getFunctionManager().getExternalFunctions()) {
            if (f.getName().contains("__atomic_") && !f.getName().contains("load")) stores.add(f);
        }
        Set<Function> users = new LinkedHashSet<>();
        for (Function s : stores) {
            users.addAll(s.getCallingFunctions(monitor));
            Address[] th = s.getFunctionThunkAddresses(true);
            if (th != null) for (var a : th) {
                Function t = getFunctionAt(a);
                if (t != null) users.addAll(t.getCallingFunctions(monitor));
            }
        }
        try (PrintWriter w = new PrintWriter(out)) {
            w.println("__atomic_store functions: " + stores.size() + ", direct users: " + users.size());
            for (Function u : users) {
                boolean self = usesOffset(u, 0x1f8);
                List<String> parents = new ArrayList<>();
                for (Function c : u.getCallingFunctions(monitor))
                    if (usesOffset(c, 0x1f8)) parents.add(c.getEntryPoint() + "");
                if (self || !parents.isEmpty())
                    w.printf("%s %s self+0x1f8=%s callers_with_0x1f8=%s%n", u.getEntryPoint(), u.getName(), self, parents);
            }
        }
        println("done -> " + out);
    }
}
