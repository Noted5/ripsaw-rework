// Create functions at every 8-byte pointer in .rdata/.data that targets .text
// but is not yet a function start (vtable-only methods).
// @category Ripsaw
import ghidra.app.script.GhidraScript;
import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.program.model.address.*;
import ghidra.program.model.mem.*;

public class VtableFuncs extends GhidraScript {
    @Override
    public void run() throws Exception {
        Memory mem = currentProgram.getMemory();
        MemoryBlock text = mem.getBlock(".text");
        int made = 0;
        for (String bn : new String[] {".rdata", ".data"}) {
            MemoryBlock b = mem.getBlock(bn);
            if (b == null) continue;
            for (Address a = b.getStart(); a.add(8).compareTo(b.getEnd()) <= 0; a = a.add(8)) {
                long v;
                try { v = mem.getLong(a); } catch (Exception e) { continue; }
                Address t;
                try { t = toAddr(v); } catch (Exception e) { continue; }
                if (t == null || !text.contains(t)) continue;
                if (getFunctionAt(t) != null) continue;
                if (getFunctionContaining(t) != null) continue;
                new DisassembleCommand(t, null, true).applyTo(currentProgram, monitor);
                if (new CreateFunctionCmd(t).applyTo(currentProgram, monitor)) made++;
            }
        }
        println("created " + made + " functions");
    }
}
