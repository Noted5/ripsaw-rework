# Batch L: live capture without the test-stream switch (proposal)

Status: **proposal, waiting for the user's review.** Nothing in this file has been sent.

## Finding (static analysis, 2026-11-20)
- The only code path that ever writes FPGA reg 0x08 is command-object slot 0xA0 (`0x23838`). The only caller that passes "start" (1) to it is `0x1efe0`, a KS **property** handler (property table at VA `0x9fb00`). It takes a start flag and a duration in seconds (default **60 s**), and arms a timer that stops the stream automatically. Every other call passes 0 (stop).
- That is a timed **test-stream mode**. The Razer package ships `RipsawUSBPortChecker.exe`, a USB bandwidth checker. `INFERRED`: `0x23838` with reg 0x08 = 3 streams the FPGA's internal colour bars (the driver's own log name for that write is `SetInterPattern`) for the port checker. Our batch F used exactly this path, which explains perfect, static colour bars at full bandwidth.
- The **real capture path** is the KS pin. Its run state (`0x22518`, state 3) calls `0x14608` (VX8897 mode set-up, then FPGA `SetVideoInputFormat` + `SetWorkMode`), then command slot 0x58 = `SELECT_INTERFACE(0, alt 1)` (`0x1d8ac`). This card has no alternate setting 1, so that call sends nothing. Then it reads EP 0x83. **Reg 0x08 is never written in this path.**
- Read-only check on the card (2026-11-20 02:35, `captures/transcripts/2026-11-20-023531-capture.txt`, 0 packets sent): with reg 0x08 = 1 (batch F's stop value), EP 0x83 gave 2 leftover transfers of old colour-bar data (75 % cyan, `93 91 2C 91`), then nothing. So reg 0x08 = 1 is "test stream off".

## Proposal
After a replug (so reg 0x08 is back at its power-on value), run the approved cold bring-up, but with the stream step changed:

`release` (W1/W2) → `boardcfg` (V1) → `rxreset` (W3–W5) → `edid` (E) → `rxpower` (P) → `vxmode` (V2) → **L**:
| # | Packet | Already approved as |
|---|---|---|
| 1 | `01 10 01 06 00` (FPGA format UYVY) | F-FMT |
| 2 | `01 10 01 01 0C` (1920 × 1080) | F-RES |
| 3 | `01 10 01 02 00` (60p) | F-FR |
| 4 | `01 10 01 05 02` (work mode on) | F-WORK |
| 5 | wait 100 ms, then read EP 0x83 (1024 × 64 KiB) | (reads) |
| 6 | **new, for approval:** `01 10 01 05 00` (work mode off, the driver's `SetIdleMode` `0x3cfb4`, which clears SYS_CTL bit 1) | — |

The difference from batch F: **no `01 10 01 08 03` (test-stream start) and no `01 10 01 08 01` (test-stream stop)**. Step 6 is the only new packet; it ends capture the way the driver's idle path does.

Optional, for approval: **P8** `02 10 01 01 08`, a read of FPGA reg 0x08 before and after, to record its power-on value. The driver never reads this register; a read of an FPGA control register is not expected to change state, but that is `INFERRED`, so it is listed separately.

## Expected result
If the theory is right: frames with the Mac's desktop instead of colour bars, and possibly the pass-through lit. If EP 0x83 stays silent, the theory is wrong or the stream needs another trigger, and we learn reg 0x08's power-on value (with P8).
