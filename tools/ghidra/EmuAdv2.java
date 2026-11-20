// Emulate an ADV7604 init routine with all I2C helpers stubbed, logging the
// register traffic in execution order. Reads return 0 unless overridden.
// Args: <outfile> <snapshot> <call>...  call = entryHex[:arg2Hex] | poke:offHex:valHex (32-bit into the ADV object)
// Reads are served from the snapshot (written values update the image); prints a diff at the end.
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

public class EmuAdv2 extends GhidraScript {
    EmulatorHelper emu;
    PrintWriter out;
    long STUB = 0x50000000L, STACK = 0x60000000L, HEAP = 0x40000000L;
    long heapNext = HEAP;
    java.util.Map<Integer,Integer> img = new java.util.HashMap<>(), snap = new java.util.HashMap<>();
    int key(long a, long r) { return (int)(((a & 0xff) << 8) | (r & 0xff)); }
    int imgGet(long a, long r) { Integer v = img.get(key(a, r)); return v == null ? 0 : v; }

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
        for (String ln : java.nio.file.Files.readAllLines(java.nio.file.Paths.get(a[1]))) {
            if (ln.startsWith("#") || ln.isBlank()) continue;
            String[] f = ln.trim().split("\\s+");
            int k = key(Long.parseLong(f[0], 16), Long.parseLong(f[1], 16));
            img.put(k, Integer.parseInt(f[2], 16)); snap.put(k, Integer.parseInt(f[2], 16));
        }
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
        for (int ai = 2; ai < a.length; ai++) {
            if (a[ai].equals("irq")) {
                /* ADV7604 IO interrupt blocks: RAW at b, STATUS b+1, CLEAR b+2, MASK2 b+3, MASK1 b+4. */
                for (int b = 0x42; b <= 0x97; b += 5) { int raw = imgGet(0x40, b), m1 = imgGet(0x40, b + 4);
                    int lat = raw & (m1 != 0 ? m1 : 0xff); img.put(key(0x40, b + 1), lat);
                    if (lat != 0) out.printf("IRQ  block 0x%02x raw 0x%02x mask1 0x%02x -> status 0x%02x%n", b, raw, m1, lat); }
                out.println("=== irq: status latched from raw"); continue; }
            if (a[ai].startsWith("devbuf:")) { String[] q = a[ai].split(":"); long off = Long.parseLong(q[1], 16); long buf = alloc(0x100); for (int k = 2; k + 1 < q.length; k += 2) wr8(buf + Long.parseLong(q[k], 16), Integer.parseInt(q[k + 1], 16)); wr64(dev + off, buf); out.println("=== dev+0x" + q[1] + " -> buffer " + a[ai]); continue; }
            if (a[ai].startsWith("devpoke:")) { String[] q = a[ai].split(":"); long off = Long.parseLong(q[1], 16); int v = (int) Long.parseLong(q[2], 16); emu.writeMemory(toAddr(dev + off), new byte[]{(byte) v, (byte) (v >> 8), (byte) (v >> 16), (byte) (v >> 24)}); out.println("=== devpoke dev+0x" + q[1] + " = 0x" + q[2]); continue; }
            if (a[ai].startsWith("mem:")) { String[] q = a[ai].split(":"); long ad = Long.parseLong(q[1], 16); int v = Integer.parseInt(q[2], 16); wr8(ad, v); out.println("=== mem 0x" + q[1] + " = 0x" + q[2] + " (forced driver global)"); continue; }
            if (a[ai].startsWith("time:")) { long ms = Long.parseLong(a[ai].substring(5)); wr64(0xfffff78000000014L, ms * 10000L); out.println("=== time " + ms + " ms (KUSER_SHARED_DATA system time)"); continue; }
            if (a[ai].startsWith("set:")) { String[] q = a[ai].split(":"); int k = key(Long.parseLong(q[1], 16), Long.parseLong(q[2], 16)); int v = Integer.parseInt(q[3], 16); img.put(k, v); out.println("=== set i2c 0x" + q[1] + " reg 0x" + q[2] + " = 0x" + q[3] + " (modelled hardware state)"); continue; }
            if (a[ai].startsWith("poke:")) { String[] q = a[ai].split(":"); long off = Long.parseLong(q[1], 16); int v = (int) Long.parseLong(q[2], 16); emu.writeMemory(toAddr(adv + off), new byte[]{(byte) v, (byte) (v >> 8), (byte) (v >> 16), (byte) (v >> 24)}); out.println("=== poke adv+0x" + q[1] + " = 0x" + q[2]); continue; }
            long bufArg = -1, arg3 = 0;
            String spec = a[ai];
            if (spec.startsWith("callbuf:")) { /* callbuf:entry:arg2:arg3:file -> R9 = buffer with file bytes */
                String[] q = spec.split(":", 5);
                byte[] fb = java.nio.file.Files.readAllBytes(java.nio.file.Paths.get(q[4]));
                bufArg = alloc(fb.length + 16); emu.writeMemory(toAddr(bufArg), fb);
                arg3 = Long.parseLong(q[3], 16);
                spec = q[1] + ":" + q[2];
                out.println("=== buffer " + fb.length + " bytes from " + q[4]);
            }
            String[] p = spec.split(":");
            long entry = Long.parseLong(p[0], 16);
            long arg2 = p.length > 1 ? Long.parseLong(p[1], 16) : 0;
            out.println("=== call 0x" + Long.toHexString(entry) + "(adv, 0x" + Long.toHexString(arg2) + ")");
            long rsp = STACK - 0x1000;
            wr64(rsp, STUB + 0x10);
            setReg("RSP", rsp);
            setReg("RCX", adv);
            if (entry == 0x40390L) { setReg("RDX", logger); setReg("R8", bus); setReg("R9", dev); }
            else { setReg("RDX", arg2); setReg("R8", arg3); setReg("R9", bufArg >= 0 ? bufArg : 0); }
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
                if (pc == 0x3d6acL) { long ad = reg("RDX") & 0xff, rg = reg("R8") & 0xff, v = reg("R9") & 0xff; int old = imgGet(ad, rg);
                    boolean clr = ad == 0x40 && rg >= 0x44 && rg <= 0x99 && (rg - 0x42) % 5 == 2;
                    if (clr) img.put(key(0x40, rg - 1), imgGet(0x40, rg - 1) & ~(int) v); else img.put(key(ad, rg), (int) v); out.printf("WR   i2c 0x%02x reg 0x%02x = 0x%02x (was 0x%02x)%s   (%s)%n", ad, rg, v, old, old == v ? "" : " *", fn); ret(0); }
                else if (pc == 0x3d5dcL) { long ad = reg("RDX") & 0xff, rg = reg("R8") & 0xff; int v = imgGet(ad, rg); out.printf("RD   i2c 0x%02x reg 0x%02x -> 0x%02x   (%s)%n", ad, rg, v, fn); wr8(reg("R9"), v); ret(0); }
                else if (pc == 0x4174cL) { long ad = reg("RDX") & 0xff, rg = reg("R8") & 0xff, m = reg("R9") & 0xff, sh = stackArg(5) & 0xff, v = stackArg(6) & 0xff; int old = imgGet(ad, rg); int nv = (int) ((((v << sh) & m) | (old & ~m)) & 0xff); img.put(key(ad, rg), nv); out.printf("RMW  i2c 0x%02x reg 0x%02x mask 0x%02x := 0x%02x  0x%02x -> 0x%02x%s   (%s)%n", ad, rg, m, (v << sh) & m, old, nv, old == nv ? "" : " *", fn); ret(0); }
                else if (pc == 0x3d978L) { long ad = reg("RDX") & 0xff, rg = reg("R8") & 0xff, buf = reg("R9"), n = stackArg(5) & 0xff; byte[] bb = emu.readMemory(toAddr(buf), (int) n); StringBuilder sb = new StringBuilder(); for (int q = 0; q < n; q++) { img.put(key(ad, rg + q), bb[q] & 0xff); sb.append(String.format(" %02x", bb[q] & 0xff)); } out.printf("WBLK i2c 0x%02x reg 0x%02x len %d:%s   (%s)%n", ad, rg, n, sb, fn); ret(0); }
                else if (pc == 0x3d784L) { long ad = reg("RDX") & 0xff, rg = reg("R8") & 0xff, buf = reg("R9"), n = stackArg(5) & 0xff; byte[] bb = new byte[(int) n]; for (int q = 0; q < n; q++) bb[q] = (byte) imgGet(ad, rg + q); emu.writeMemory(toAddr(buf), bb); out.printf("RBLK i2c 0x%02x reg 0x%02x len %d   (%s)%n", ad, rg, n, fn); ret(0); }
                else if (pc == 0x1fc40L) { out.printf("WAIT %d ms   (%s)%n", reg("RCX"), fn); ret(0); }
                else if (pc == STUB + 0x20) { out.printf("GPIO PCA9539A port %d pin %d dir %s value %d   (%s)%n", reg("RDX") & 0xff, reg("R8") & 0xff, (reg("R9") & 0xff) == 0 ? "out" : "in", stackArg(5) & 0xff, fn); ret(0); }
                else if (pc == STUB) { ret(0); }
            }
        }
        out.println("=== net changes vs snapshot (map reg: snapshot -> final), EDID map 0x6c omitted");
        java.util.List<Integer> ks = new java.util.ArrayList<>(img.keySet()); java.util.Collections.sort(ks);
        for (int k : ks) { int m = k >> 8; if (m == 0x6c) continue; Integer o = snap.get(k); int v = img.get(k);
            if (o == null || o != v) out.printf("DIFF 0x%02x 0x%02x: %s -> 0x%02x%n", m, k & 0xff, o == null ? "(not in snapshot)" : String.format("0x%02x", o), v); }
        out.close();
        emu.dispose();
    }
}
