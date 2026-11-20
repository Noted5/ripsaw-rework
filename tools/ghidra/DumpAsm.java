// Dump disassembly for address ranges. Args: <outfile> <startHex>:<endHex> ...
// @category Ripsaw
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import java.io.*;
public class DumpAsm extends GhidraScript {
    @Override public void run() throws Exception {
        String[] a = getScriptArgs();
        PrintWriter out = new PrintWriter(new FileWriter(a[0]));
        for (int i = 1; i < a.length; i++) {
            String[] r = a[i].split(":");
            out.println("=== " + a[i]);
            InstructionIterator it = currentProgram.getListing().getInstructions(toAddr(Long.parseLong(r[0], 16)), true);
            while (it.hasNext()) { Instruction ins = it.next(); if (ins.getAddress().getOffset() > Long.parseLong(r[1], 16)) break; out.println(ins.getAddress() + "  " + ins); }
        }
        out.close();
    }
}
