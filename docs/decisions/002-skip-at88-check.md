# 002: Do not perform the AT88 anti-clone check

Date: 2026-11-19

## Context
The Windows driver initialises an Atmel AT88 CryptoMemory chip on the card and runs an authentication check (`CryptoAT88::CustomizeHWInit`, `isCryptoInit`, `CryptoCheck`) before it brings the card up. If the check fails, the driver tears itself down. The AT88 traffic uses bulk opcodes 0x05–0x09 (`docs/protocol-spec.md` §4.6). The same library can blow fuses and clear the chip.

## Evidence
- The check result is used only by the host driver: a failed check runs the driver's own teardown (`0x11930`). Nothing is written to the FPGA or FX3 as a result (`OBSERVED` in `0x12fa0`).
- The driver itself skips the whole check when the registry value `Key` equals 0x153B74E (`OBSERVED`), presumably for factory use. So the vendor runs the card without this check.

## Options
1. Reproduce the check. That needs the AVerMedia secret and sends traffic to a chip whose wrong use is irreversible.
2. Skip it, as the vendor's own bypass does.

## Choice
Option 2. Opcodes 0x05–0x09 stay on the never-send list.

## Reason
This is interoperability with a card the user owns, not a content-protection measure (HDCP handling is separate and stays intact). Skipping the check removes the only path that talks to an irreversible chip. Risk: if the card itself refused to stream without it, capture would fail at Phase 3. The vendor bypass makes this unlikely (`INFERRED`).
