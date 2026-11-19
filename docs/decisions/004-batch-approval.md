# 004: Approval by reviewed batches, and a read-only pattern for the receiver

Date: 2026-11-19. Decided by the user ("Reviewed batches").

## Context
The receiver bring-up and EDID load are a few hundred writes to volatile ADV7604 registers (spec §5.4, §5.5). Approving them one at a time, as with W1–W5, would take days of round trips.

## Options
1. One approval per packet.
2. Reviewed batches: each batch has a dry-run listing of every packet, its evidence, a guard (state that must be read first), and a readback check. One user approval per batch.

## Choice
Option 2, plus a read-only pattern rule.

## Rules
- **Read patterns:** single-byte register reads (opcode 0x02, `wlen` = 1, `rlen` = 1) of the receiver's register maps, any register. The user approved "single-byte reads of the receiver's register pages". A map is added once its address is confirmed on the card: R1 IO (0x40), R2 HDMI (0x68), R3 repeater (0x64), R4 EDID (0x6C). Reason: reads of these maps change no state. The ADV7604 clears interrupts by writing its CLEAR registers, not by reading (`INFERRED` from the public register layout and the Linux driver, which never relies on read side effects). 
- **Write batches:** listed in `docs/write-allowlist.md` under "Batches". A batch goes into code only after the user approves it. Each batch is sent by one command with a guard and a readback. If any step fails, the command stops and sends nothing more.
- **Unchanged:** the never-send list (spec §0), flash and security-chip exclusions, and logging of every transfer.
