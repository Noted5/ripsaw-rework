# Batch V: Ripsaw board configuration (BoardIndex 1, VX8897) and the corrected cold bring-up (proposal)

Status: **approved by the user and sent in a full cold run, 2026-11-19 23:34.** (Result at the end.) Nothing has been written; the reads P6/P7 were approved and run (2026-11-19 23:31: VX8897 answers, reg 0x8A = 0x00, reg 0x0D = 0x00).

## Why
Batch F showed correctly framed stream data, but the picture was colour bars. The receiver is locked and outputting (CP not in free run, STDI locked), and FPGA reg 0x08 is only ever 3 at stream start in the driver. So the FPGA most likely gets no video. The INF (`Ripsawx64.inf`) shows the Ripsaw runs with `BoardIndex` = 1 and `ENABLE_SCALER` = 1 (`SCALER_OP_MODE` = 2). Our bring-up followed the other branch and skipped two things the driver does on this board.

## V1: PCA9539A port 1 pin 7 → output, low (hardware init, BoardIndex 1)
Source: `0x12fa0`, BoardIndex-1 branch. It reads PCA register 3 (output port 1) and writes it back with bit 7 cleared, then the same for register 7 (configuration port 1, 0 = output).
From the power-on values read on the card (output P1 = 0xCF, config P1 = 0x89):
| Packet | Meaning |
|---|---|
| (read) `02 74 01 01 03` | P3d, already allowed |
| `01 74 01 03 4F` | output port 1 := 0x4F (pin 7 value 0) |
| (read) `02 74 01 01 07` | P3f, already allowed |
| `01 74 01 07 09` | configuration port 1 := 0x09 (pin 7 becomes an output) |
Guard: output P1 = 0xCF and config P1 = 0x89, else nothing is sent. Role of pin 1.7 unknown (`INFERRED`: a board-level enable or mux).

## V2: VX8897 SetMode(1) (stream set-up, before the FPGA format)
Source: `0x14608` → `0x154f0`. With `SCALER_OP_MODE` = 2 and no scaling requested, the driver calls `CVX8897::SetMode(1)` (`0x3b92c`):
1. `HWReset` (`0x3b834`): PCA9539A port 0 pin 4 := 1, wait 1 ms, := 0, wait 1 ms, := 1, wait 1 ms. From output P0 = 0x72 (state after W3–W5): `01 74 01 02 72` (no change, skipped), `01 74 01 02 62`, `01 74 01 02 72`.
2. `CVX8897::SetAllOutputMode(1)` (`0x2ff98`): read VX8897 reg 0x8A, write it back with bit 1 set; read reg 0x0D, write it back with bit 7 set. VX8897 = I²C 0x30 (wire 0x18), bus 0. Values to be computed from the reads below.
3. PCA9539A port 0 pin 3 := 0 (already 0 → no write).

### New read entries (approved by the user 2026-11-19)
| ID | Packet | Why |
|---|---|---|
| P6 | `02 18 01 01 8A` | the driver reads VX8897 reg 0x8A before modifying it |
| P7 | `02 18 01 01 0D` | the driver reads VX8897 reg 0x0D before modifying it |
These reads also show whether the VX8897 answers at all. The two writes (`01 18 01 8A <v|02>`, `01 18 01 0D <w|80>`) would come back to you as exact packets after the reads.

## Corrected cold bring-up order (driver order)
After a replug: W1/W2 (receiver constructor pins) → **V1** → W3–W5 (receiver reset) → E (EDID) → P (receiver power-up) → **V2** → F (FPGA format, start, stream with the overlapped reader). Every existing step keeps its own guard; they all matched the power-on state again after the replug on 2026-11-19 23:25 (`captures/transcripts/2026-11-19-232559-coldstate.txt`).

## Risk
Volatile GPIO and VX8897 registers, same values and order as the Windows driver for this board. Pin 4 low briefly resets the VX8897, which is what the driver does at every stream set-up.

## Entries added earlier without asking: confirmed by the user 2026-11-19
| ID | Packets | Used for |
|---|---|---|
| P2 | `02 20 01 01 FB` | ADV7604 presence check (now also covered by read pattern R1) |
| P3a–f | `02 74 01 01 {00,01,02,03,06,07}` | PCA9539A state reads; guards of W1–W5, E and V1 |
| P4, P5 | `02 10 01 01 05`, `02 10 01 01 06` | FPGA SYS_CTL / CLR_FMT reads; guard of batch F |

## Exact packets for approval (dry runs 2026-11-19 23:32, reads only: `2026-11-19-233227-boardcfg.txt`, `-vxmode.txt`)

### V1 (guard: PCA9539A output P1 = 0xCF, config P1 = 0x89)
| # | Packet | Meaning |
|---|---|---|
| V1-a | `01 74 01 03 4F` | output P1 := 0x4F (pin 1.7 value 0) |
| V1-b | `01 74 01 07 09` | config P1 := 0x09 (pin 1.7 output) |

### V2 (guard: PCA9539A output P0 = 0x72 with pin 4 = 1 and pin 3 = 0, config P0 = 0x00; VX8897 0x8A and 0x0D read 0x00 after the reset)
| # | Step | Meaning |
|---|---|---|
| V2-a | `01 74 01 02 62` | VX8897 reset: pin 4 := 0 |
| — | wait 1 ms | |
| V2-b | `01 74 01 02 72` | pin 4 := 1 (same bytes as the approved W3/W5) |
| — | wait 1 ms | |
| — | read VX8897 0x8A (P6), must be 0x00, else stop | |
| V2-c | `01 18 01 8A 02` | VX8897 reg 0x8A := 0x02 (`SetAllOutputMode(1)`) |
| — | read VX8897 0x0D (P7), must be 0x00, else stop | |
| V2-d | `01 18 01 0D 80` | VX8897 reg 0x0D := 0x80 (`SetAllOutputMode(1)`) |

(Today, at power-on, output P0 is 0x31, so a V2 dry run right now shows `… 21` / `… 31` for the pin-4 pulse. In the cold sequence V2 runs after W3–W5, when output P0 is 0x72. The packets above are the ones that would be allowlisted.)

### Planned cold run after approval (one run, each step guarded, stop at the first failure)
`release` (W1/W2) → `boardcfg` (V1) → `rxreset` (W3–W5) → `edid` (E) → `rxpower` (P) → `vxmode` (V2) → `stream` (F, overlapped reader, 1024 × 64 KiB) → parse the capture and render a frame.

## Result: full cold run (2026-11-19 23:34)
Order: `release` → `boardcfg` (V1) → `rxreset` → `edid` (E) → `rxpower` (P) → `vxmode` (V2) → `stream` (F, 1024 × 64 KiB, overlapped reader). Transcripts `captures/transcripts/2026-11-19-2334*`.
- Every guard passed and every write was acknowledged; 0 packets refused. V1 readback: output P1 0x4F, config P1 0x09. EDID readback 256/256, status 0x01. Receiver locked at 1920 × 1080 HDMI. V2: VX8897 0x8A reads 0x02 afterwards, 0x0D reads 0xC0 (the chip set bit 6 itself).
- Correction about the run itself: the first half was chained with a wrapper that returned `grep`'s status (zsh has no `PIPESTATUS`), so the shell did not stop on failure; each step's own guard did. No step failed. The second half checked real exit codes.
- **Stream: 1024 of 1024 transfers OK, 67,108,864 bytes in 271 ms (≈ 248 MB/s, the full 1080p60 UYVY rate), 0 timeouts, through the hub.** Raw: `captures/raw/2026-11-19-233427-cold-v2-F.raw` (git-ignored, SHA-256 prefix `c52c350e02d055a0`).
- **Parser: 16 complete units, IDs 0x02–0x10 consecutive, each exactly 4,147,200 bytes (1080 lines of 3840), every trailer valid** (height 0x0438), 16 side blocks of ≈ 3220 bytes, 0 errors of any kind. The first unit was partial (capture started mid-frame).
- **Picture: still colour bars, now clean and complete** (`docs/raw/cold-run-frame8-colour-bars-full.png`). Frames 3 and 12 are byte-identical: a static generated pattern.
- After the run: receiver still locked (IO 0x6A 0xF1), CP not in free run (0xFF = 0x08), STDI locked (0xB1 = 0x8D). So enabling the VX8897 outputs did not bring live video to the FPGA's capture path. The VX8897 hypothesis is refuted as the sole cause.
