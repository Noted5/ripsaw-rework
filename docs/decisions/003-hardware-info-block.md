# 003: Hardware-info block (DevConfig) without reading flash, pending user decision

Date: 2026-11-19. Status: **open, needs the user's decision before Phase 3 init.**

## Context
At start-up the Windows driver reads 512 bytes of FX3 flash (`0E 02 07 FE 02 00`) and keeps the last 32 bytes as "hardware info". Byte 0x13 (`DevConfig`) and byte 0x12 select optional board features. If byte 0x13 is 0xFF, the driver uses 3.

## Options
1. Never read flash. Use the driver's own fallback, DevConfig = 3, and treat byte 0x12 as non-zero. Risk: wrong feature bits for this board.
2. Ask the user to approve one read-only flash read (opcode 0x0E, exactly the packet above), log it, and save the 512 bytes to `captures/`. Electrically it is a read. CLAUDE.md still forbids flash-like traffic without approval.

## Current choice
Option 1 for any dry-run or first bring-up. Option 2 only if the user approves it explicitly.
