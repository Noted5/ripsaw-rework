// Export: decompiled C for every function plus an index of referenced strings
// and called imports. Output is private analysis material (not for the repo).
// @category Ripsaw
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import java.io.*;
import java.util.*;

public class ExportAll extends GhidraScript {
    @Override
    public void run() throws Exception {
        String outDir = getScriptArgs().length > 0 ? getScriptArgs()[0] : "/tmp";
        PrintWriter c = new PrintWriter(new FileWriter(outDir + "/decomp.c"));
        PrintWriter idx = new PrintWriter(new FileWriter(outDir + "/index.tsv"));
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        Listing listing = currentProgram.getListing();
        ReferenceManager rm = currentProgram.getReferenceManager();
        FunctionIterator it = listing.getFunctions(true);
        int n = 0;
        while (it.hasNext() && !monitor.isCancelled()) {
            Function f = it.next();
            Set<String> strs = new LinkedHashSet<>();
            Set<String> calls = new LinkedHashSet<>();
            InstructionIterator ii = listing.getInstructions(f.getBody(), true);
            while (ii.hasNext()) {
                Instruction ins = ii.next();
                for (Reference r : ins.getReferencesFrom()) {
                    Address to = r.getToAddress();
                    Data d = listing.getDataAt(to);
                    if (d != null && d.hasStringValue()) {
                        Object v = d.getValue();
                        strs.add(String.valueOf(v).replace("\t", " ").replace("\n", "\\n"));
                    }
                    if (r.getReferenceType().isCall() || r.getReferenceType().isIndirect() || r.getReferenceType().isData()) {
                        Function t = getFunctionAt(to);
                        Symbol s = getSymbolAt(to);
                        if (t != null && t.isExternal()) calls.add(t.getName());
                        else if (s != null && s.isExternal()) calls.add(s.getName());
                        else if (s != null && s.getSource() == SourceType.IMPORTED && s.getName().contains("::") == false && to.getAddressSpace().isExternalSpace()) calls.add(s.getName());
                        else if (d != null && d.isPointer()) {
                            Object pv = d.getValue();
                            if (pv instanceof Address) {
                                Symbol ps = getSymbolAt((Address) pv);
                                if (ps != null && ps.isExternal()) calls.add(ps.getName());
                            }
                        }
                    }
                }
            }
            idx.println(f.getEntryPoint() + "\t" + f.getName() + "\t" + f.getBody().getNumAddresses()
                + "\t" + String.join(" | ", calls) + "\t" + String.join(" || ", strs));
            DecompileResults res = di.decompileFunction(f, 60, monitor);
            c.println("// ==== " + f.getEntryPoint() + " " + f.getName());
            if (res != null && res.decompileCompleted()) c.println(res.getDecompiledFunction().getC());
            else c.println("// decompile failed");
            n++;
        }
        c.close(); idx.close();
        println("exported " + n + " functions");
    }
}
