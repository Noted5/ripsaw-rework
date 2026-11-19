// Emulate an ADV7604 init routine with all I2C helpers stubbed, logging the
// register traffic in execution order. Reads return 0 unless overridden.
// Args: <outfile> <entryHex[:arg2Hex]> ... (run in sequence on the same objects; 40390 = constructor)
// @category Ripsaw
import ghidra.app.script.GhidraScript;
import ghidra.app.emulator.EmulatorHelper;
import ghidra.program.model.address.*;
import ghidra.program.model.symbol.*;
import ghidra.program.model.listing.*;
import java.io.*;
import java.math.BigInteger;
import java.util.*;
import ghidra.pcode.emulate.BreakCallBack;
import ghidra.pcode.pcoderaw.PcodeOpRaw;

public class EmuAdv extends GhidraScript {
    EmulatorHelper emu;
    PrintWriter out;
    long STUB = 0x50000000L, STACK = 0x60000000L, HEAP = 0x40000000L;
    long heapNext = HEAP;

    long alloc(int n) { long a = heapNext; heapNext += (n + 0xfff) & ~0xfffL; byte[] z = new byte[n]; emu.writeMemory(toAddr(a), z); return a; }
    long reg(String r) { return emu.readRegister(r).longValue(); }
    void setReg(String r, long v) { emu.writeRegister(r, BigInteger.valueOf(v)); }
    long rd64(long a) { byte[] b = emu.readMemory(toAddr(a), 8); long v = 0; for (int i = 7; i >= 0; i--) v = (v << 8) | (b[i] & 0xff); return v; }
    void wr64(long a, long v) { byte[] b = new byte[8]; for (int i = 0; i < 8; i++) b[i] = (byte) (v >> (8 * i)); emu.writeMemory(toAddr(a), b); }
    void wr8(long a, int v) { emu.writeMemory(toAddr(a), new byte[] {(byte) v}); }
    void ret(long rax) { long rsp = reg("RSP"); long ra = rd64(rsp); setReg("RSP", rsp + 8); setReg("RAX", rax); setReg("RIP", ra); }
    long stackArg(int i) { return rd64(reg("RSP") + 8 + 8L * (i - 1)); } // i>=5: 5th arg at rsp+0x28

    // fake object whose vtable slots all point to STUB
    long fakeObj(int size) {
        long vt = alloc(0x400);
        for (int k = 0; k < 0x400; k += 8) wr64(vt + k, STUB);
        long o = alloc(size);
        wr64(o, vt);
        return o;
    }

    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        out = new PrintWriter(new FileWriter(a[0]));
        emu = new EmulatorHelper(currentProgram);
        BreakCallBack nop = new BreakCallBack() { @Override public boolean pcodeCallback(PcodeOpRaw op) { return true; } };
        emu.registerCallOtherCallback("LOCK", nop);
        emu.registerCallOtherCallback("UNLOCK", nop);
        // patch every import pointer to STUB
        SymbolTable st = currentProgram.getSymbolTable();
        ReferenceManager rm = currentProgram.getReferenceManager();
        for (Symbol s : st.getExternalSymbols()) {
            for (Reference r : s.getReferences()) {
                Address from = r.getFromAddress();
                Data d = getDataAt(from);
                if (d != null && d.isPointer()) wr64(from.getOffset(), STUB);
            }
        }
        // objects
        long logger = fakeObj(0x100);
        long bus = fakeObj(0x100);
        long pca = fakeObj(0x100);
        long pvt = rd64(pca); wr64(pvt + 0x18, STUB + 0x20); // SetGPIO
        long dev = alloc(0x2000);
        wr64(dev + 0x98, pca);
        wr64(dev + 0x58, logger);
        long adv = fakeObj(0x2000);
        wr64(adv + 0x58, logger);
        wr64(adv + 0x60, bus);
        wr64(adv + 0x68, dev);
        wr64(adv + 0x78, 0x80b60L);   // real map-address table
        wr64(adv + 0x128, 0x714b4L);  // param_1[0x25] from the constructor
        wr8(adv + 0x490, 0x0f);       // param_1[0x92]
        byte[] stk = new byte[0x20000]; emu.writeMemory(toAddr(STACK - 0x20000), stk);
        long[] hooks = {0x3d6acL, 0x3d5dcL, 0x4174cL, 0x3d978L, 0x3d784L, 0x1fc40L, STUB, STUB + 0x10, STUB + 0x20};
        for (long h : hooks) emu.setBreakpoint(toAddr(h));
        for (int ai = 1; ai < a.length; ai++) {
            String[] p = a[ai].split(":");
            long entry = Long.parseLong(p[0], 16);
            long arg2 = p.length > 1 ? Long.parseLong(p[1], 16) : 0;
            out.println("=== call 0x" + Long.toHexString(entry) + "(adv, 0x" + Long.toHexString(arg2) + ")");
            long rsp = STACK - 0x1000;
            wr64(rsp, STUB + 0x10);
            setReg("RSP", rsp);
            setReg("RCX", adv);
            if (entry == 0x40390L) { setReg("RDX", logger); setReg("R8", bus); setReg("R9", dev); }
            else { setReg("RDX", arg2); setReg("R8", 0); setReg("R9", 0); }
            setReg("RIP", entry);
            int steps = 0;
            while (steps++ < 200000 && !monitor.isCancelled()) {
                boolean ok = emu.run(monitor);
                long pc = emu.getExecutionAddress().getOffset();
                if (!ok && !Arrays.stream(hooks).anyMatch(h -> h == pc)) {
                    out.println("FAULT at 0x" + Long.toHexString(pc) + ": " + emu.getLastError());
                    break;
                }
                String fn = "";
                Function cf = getFunctionContaining(toAddr(rd64(reg("RSP"))));
                if (cf != null) fn = cf.getName();
                if (pc == STUB + 0x10) { out.println("END rax=0x" + Long.toHexString(reg("RAX"))); break; }
                if (pc == 0x3d6acL) { out.printf("WR   i2c 0x%02x reg 0x%02x = 0x%02x   (%s)%n", reg("RDX") & 0xff, reg("R8") & 0xff, reg("R9") & 0xff, fn); ret(0); }
                else if (pc == 0x3d5dcL) { out.printf("RD   i2c 0x%02x reg 0x%02x -> 0   (%s)%n", reg("RDX") & 0xff, reg("R8") & 0xff, fn); wr8(reg("R9"), 0); ret(0); }
                else if (pc == 0x4174cL) { out.printf("RMW  i2c 0x%02x reg 0x%02x mask 0x%02x shift %d val 0x%02x   (%s)%n", reg("RDX") & 0xff, reg("R8") & 0xff, reg("R9") & 0xff, stackArg(5) & 0xff, stackArg(6) & 0xff, fn); ret(0); }
                else if (pc == 0x3d978L) { out.printf("WBLK i2c 0x%02x reg 0x%02x args 0x%x 0x%x   (%s)%n", reg("RDX") & 0xff, reg("R8") & 0xff, reg("R9"), stackArg(5), fn); ret(0); }
                else if (pc == 0x3d784L) { out.printf("RBLK i2c 0x%02x reg 0x%02x args 0x%x 0x%x   (%s)%n", reg("RDX") & 0xff, reg("R8") & 0xff, reg("R9"), stackArg(5), fn); ret(0); }
                else if (pc == 0x1fc40L) { out.printf("WAIT %d ms   (%s)%n", reg("RCX"), fn); ret(0); }
                else if (pc == STUB + 0x20) { out.printf("GPIO PCA9539A port %d pin %d dir %s value %d   (%s)%n", reg("RDX") & 0xff, reg("R8") & 0xff, (reg("R9") & 0xff) == 0 ? "out" : "in", stackArg(5) & 0xff, fn); ret(0); }
                else if (pc == STUB) { ret(0); }
            }
        }
        out.close();
        emu.dispose();
    }
}
