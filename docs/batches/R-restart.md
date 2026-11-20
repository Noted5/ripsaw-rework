# Batch R: clean stream restart (proposal)

Status: **proposal, waiting for the user's approval.** Nothing in this file has been sent.

## Problem (observed on the card, 2026-11-20)
- After a cold power-on and bring-up, `live` delivers complete frames (4,147,200 bytes each).
- After the stream was stopped (L-IDLE) and started again (F-WORK), **every frame is exactly 32,768 bytes short** (4,114,432 bytes), and the missing 32 KiB block appears after the frame's trailer and audio block. Runs: `captures/transcripts/2026-11-20-02491*-run.txt`, `-024955-run.txt`; the earlier `live-audio` capture shows the same.
- Draining EP 0x83 with reads before starting (no writes) does not fix it (`2026-11-20-025034-capture.txt`), so the offset is in the card's pipeline, not in host buffers.
- Continuous streaming itself is solid: 10 s at 249.7 MB/s, 38,457 transfers, 0 USB timeouts or errors.

## What the driver does
- Its parser counts frames that are short by a multiple of 16 KiB (`(expected − received) & 0x3FFF == 0`, `0x267bc`), exactly this case.
- The "FPGA workaround" (`0x46540`, when such counters reach 4) runs `0x147e8`: if FPGA work mode is on, `SetIdleMode` (reg 0x05 bit 1 cleared), then **opcode 0x14** (command slot 0x98, `0x23c84`: a one-byte packet `14`, no reply). It also clears a flag, so the next set-up repeats the VX8897 `SetMode(1)` (reset pulse + output enable), then the FPGA format and work mode (`0x14608`).
- A separate restart routine (`0x1f8e0`) does: **opcode 0x14**, wait 100 ms, `SetIdleMode`, wait 100 ms, `SetWorkMode`.
- `INFERRED`: opcode 0x14 tells the FX3 to reset or flush its stream (DMA) channel. It is not one of the banned opcodes (0x05–0x09 security chip, 0x0D/0x0E/0x15/0x16 flash), has no arguments, and the driver uses it in its normal stop/restart paths.

## Proposal
New packet for approval: **R-FLUSH `14`** (one byte on EP 0x01, no reply).

Restart sequence, as in `0x1f8e0`: `14` → wait 100 ms → `01 10 01 05 00` (L-IDLE, approved) → wait 100 ms → `01 10 01 05 02` (F-WORK, approved), then stream. If frames are still 32 KiB short, add the driver's other half: VX8897 `SetMode(1)` again (the approved V2 packets, guard adapted to the post-V2 register values).

Use it in `ripsawctl run` for every start and stop. Test: 3 s run, then the 20 stop/start cycles of Gate G2.

## Risk
Unknown FX3 command semantics (`INFERRED` from the driver's use only), but used by the vendor driver whenever it restarts the stream. One byte, no data.
