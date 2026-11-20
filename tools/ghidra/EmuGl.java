// Emulate the GL730 audio mixer init (0x3bc68) with all I/O stubbed and logged.
// Registry reads return the Ripsaw INF values. Args: <outfile>
// @category Ripsaw
import ghidra.app.script.GhidraScript;
import ghidra.app.emulator.EmulatorHelper;
import ghidra.pcode.emulate.BreakCallBack;
import ghidra.pcode.pcoderaw.PcodeOpRaw;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.math.BigInteger;
import java.util.*;

public class EmuGl extends GhidraScript {
    EmulatorHelper emu;
    PrintWriter out;
    long STUB = 0x50000000L, STACK = 0x60000000L, HEAP = 0x40000000L, heapNext = HEAP;

    long alloc(int n) { long a = heapNext; heapNext += (n + 0xfff) & ~0xfffL; emu.writeMemory(toAddr(a), new byte[n]); return a; }
    long reg(String r) { return emu.readRegister(r).longValue(); }
    void setReg(String r, long v) { emu.writeRegister(r, BigInteger.valueOf(v)); }
    long rd64(long a) { byte[] b = emu.readMemory(toAddr(a), 8); long v = 0; for (int i = 7; i >= 0; i--) v = (v << 8) | (b[i] & 0xff); return v; }
    void wr64(long a, long v) { byte[] b = new byte[8]; for (int i = 0; i < 8; i++) b[i] = (byte) (v >> (8 * i)); emu.writeMemory(toAddr(a), b); }
    void wr32(long a, long v) { byte[] b = new byte[4]; for (int i = 0; i < 4; i++) b[i] = (byte) (v >> (8 * i)); emu.writeMemory(toAddr(a), b); }
    void wr8(long a, int v) { emu.writeMemory(toAddr(a), new byte[] {(byte) v}); }
    void ret(long rax) { long rsp = reg("RSP"); long ra = rd64(rsp); setReg("RSP", rsp + 8); setReg("RAX", rax); setReg("RIP", ra); }
    long stackArg(int i) { return rd64(reg("RSP") + 8 + 8L * (i - 1)); }
    String wstr(long a) { StringBuilder sb = new StringBuilder(); for (int i = 0; i < 64; i++) { byte[] b = emu.readMemory(toAddr(a + 2L * i), 2); int c = (b[0] & 0xff) | ((b[1] & 0xff) << 8); if (c == 0) break; sb.append((char) c); } return sb.toString(); }
    long fakeObj(int size) { long vt = alloc(0x400); for (int k = 0; k < 0x400; k += 8) wr64(vt + k, STUB); long o = alloc(size); wr64(o, vt); return o; }

    @Override
    public void run() throws Exception {
        out = new PrintWriter(new FileWriter(getScriptArgs()[0]));
        emu = new EmulatorHelper(currentProgram);
        BreakCallBack nop = new BreakCallBack() { @Override public boolean pcodeCallback(PcodeOpRaw op) { return true; } };
        emu.registerCallOtherCallback("LOCK", nop);
        emu.registerCallOtherCallback("UNLOCK", nop);
        for (Symbol s : currentProgram.getSymbolTable().getExternalSymbols())
            for (Reference r : s.getReferences()) { Data d = getDataAt(r.getFromAddress()); if (d != null && d.isPointer()) wr64(r.getFromAddress().getOffset(), STUB); }
        Map<String, Integer> regv = new HashMap<>();
        regv.put("ANALOG_INPUT", 0); regv.put("PC_GAME_VOLUME", 1); regv.put("PC_EXTERNAL_VOLUME", 2);
        regv.put("TX_GAME_VOLUME", 3); regv.put("TX_EXTERNAL_VOLUME", 4);
        long logger = fakeObj(0x100), bus = fakeObj(0x100), pca = fakeObj(0x100);
        wr64(rd64(pca) + 0x18, STUB + 0x20);
        long gl = alloc(0x100);
        wr64(gl + 0x08, logger); wr64(gl + 0x10, bus); wr64(gl + 0x18, pca); wr64(gl + 0x20, alloc(0x100));
        emu.writeMemory(toAddr(STACK - 0x20000), new byte[0x20000]);
        long rsp = STACK - 0x1000; wr64(rsp, STUB + 0x10); setReg("RSP", rsp);
        setReg("RCX", gl); setReg("RIP", 0x3bc68L);
        long[] hooks = {0x3c520L, 0x3c564L, 0x3c5a0L, 0x20744L, STUB, STUB + 0x10, STUB + 0x20};
        for (long h : hooks) emu.setBreakpoint(toAddr(h));
        int steps = 0;
        while (steps++ < 100000 && !monitor.isCancelled()) {
            boolean ok = emu.run(monitor);
            long pc = emu.getExecutionAddress().getOffset();
            if (!ok && Arrays.stream(hooks).noneMatch(h -> h == pc)) { out.println("FAULT at 0x" + Long.toHexString(pc) + ": " + emu.getLastError()); break; }
            if (pc == STUB + 0x10) { out.println("END"); break; }
            if (pc == 0x3c520L) { out.printf("WR   gl730 reg 0x%02x = 0x%02x%n", reg("RDX") & 0xff, reg("R8") & 0xff); ret(0); }
            else if (pc == 0x3c564L) { out.printf("RD   gl730 reg 0x%02x%n", reg("RDX") & 0xff); wr8(reg("R8"), 0); ret(0); }
            else if (pc == 0x3c5a0L) { out.printf("BITS gl730 reg 0x%02x value 0x%02x pos %d width %d%n", reg("RDX") & 0xff, reg("R8") & 0xff, reg("R9") & 0xff, stackArg(5) & 0xff); ret(0); }
            else if (pc == 0x20744L) { String name = wstr(reg("R8")); Integer v = regv.get(name); long outp = reg("R9");
                if (v != null) { wr32(outp, v); out.printf("REG  %s -> %d%n", name, v); ret(0); } else { out.printf("REG  %s -> (not set)%n", name); ret(0xC0000034L); } }
            else if (pc == STUB + 0x20) { out.printf("GPIO PCA9539A port %d pin %d dir %s value %d%n", reg("RDX") & 0xff, reg("R8") & 0xff, (reg("R9") & 0xff) == 0 ? "out" : "in", stackArg(5) & 0xff); ret(0); }
            else if (pc == STUB) {
                long ra = rd64(reg("RSP"));
                if (reg("RDX") > 100 && reg("RDX") < 1000000 && getFunctionContaining(toAddr(ra)) != null && getFunctionContaining(toAddr(ra)).getEntryPoint().getOffset() == 0x3bc68L)
                    out.printf("WAIT %d us (maybe)%n", reg("RDX"));
                ret(0);
            }
        }
        out.close();
        emu.dispose();
    }
}
