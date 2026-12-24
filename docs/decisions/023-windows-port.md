# 023: Windows port: one core, a small platform layer, WinUSB, MinGW-w64 (2026-12-24)

## Context
The user wants Ripsaw rework on Windows. This request extends the "native arm64 only" default in CLAUDE.md, which stays in force for the Mac build.

The PC, read-only checks on 2026-12-24 (`OBSERVED`):
- Windows 11 Pro 26H2 x64 (build 26300), Ryzen 5 5600, RTX 3070, Gigabyte B550 AORUS ELITE V2.
- OBS 33.0.3, Steam version (`C:\Program Files (x86)\Steam\steamapps\common\OBS Studio`).
- The card is on root-hub port 2 of the chipset USB controller, with **no hub in between**, and runs at **SuperSpeed** (hub driver flags 3, bcdUSB 3.00).
- **No driver is bound** (device problem code 28). The Razer driver isn't installed, so nothing has to be replaced.
- No Windows USB trace of the Razer driver was made or is planned.

## Options
1. **Driver:**
   - WinUSB (part of Windows, Microsoft-signed), chosen by hand in Device Manager;
   - WinUSB through an INF of our own. It needs a signature, so a self-signed certificate in the PC's trust store (this is what Zadig does);
   - a kernel driver of our own: needs a paid certificate and Microsoft's signing.
2. **Compiler:**
   - MSVC: has no POSIX threads, `nanosleep`, `clock_gettime` or `__atomic`, so most core files would need changes;
   - MinGW-w64: has all of them, and OBS's plugin interface is plain C.
3. **Code:** a separate Windows core, or the same core with a platform layer.

## Choice
- **WinUSB, chosen by hand in Device Manager.** No certificate and no third-party driver tool. Undo: uninstall the device in Device Manager. An installer needs another answer later, because this choice is per PC and per USB port.
- **MinGW-w64**, everything linked statically.
- **One core.** `src/core/platform.{h,c}` holds everything that differs: SHA-256 (now our own code on every platform, instead of CommonCrypto), stream thread priority, sleep prevention, log folder, and file helpers.
- The write allowlist and the transcripts are unchanged: the same packets as on the Mac, nothing new.

## Details that matter
- POSIX lets the transcript rotation rename an open file. Windows only does so if the file was opened with `FILE_SHARE_DELETE`, so transcripts are opened through `rs_plat_fopen`.
- Transcripts keep `\n` line endings on Windows, and paths are UTF-8.

## Check
- Linux: core, parser, aclock, edid, capture and session tests pass with ASan/UBSan and again with TSan.
- Windows: all tools and tests compile and link with warnings as errors. Results on the PC: `docs/windows-port.md`.
- macOS: **not rebuilt yet.** The Mac code was moved, not changed, but it needs a build and test run on the Mac.
