# 007: HDMI pass-through via the ADV7511, built from the emulated driver path

## Context
The Lenovo on Ripsaw HDMI OUT stayed dark through every capture batch. Static work found a full ADV7511 transmitter driver inside the Windows driver. It runs only when DevConfig byte 0x13 bit 3 is set (flash; decision 003 keeps flash unread). A read-only probe (R9) confirmed an ADV7511 at 0x7A, powered down, seeing the monitor.

## Options
1. Read DevConfig from flash (decision 003) and follow the driver exactly. Needs a flash read the user has not approved.
2. Write an ADV7511 set-up from the public Linux driver.
3. Emulate the Windows driver's TX path with real register snapshots and send the resulting sequence as reviewed batches.

## Choice
Option 3, cross-checked against Linux (option 2) for register meaning.

## Reason
It reproduces what the vendor driver does on this board, without a flash read. It still lets each step be reviewed. Linux confirms the fixed-register values and bit meanings. Two lessons from the run:
- An emulation path that never sees the receiver's events (AVI InfoFrame) misses settings. This is how the 4:4:4 input format got into T1; T3 fixed it.
- When shrinking a driver sequence, a write that "changes nothing" can still matter. ADV7511 CSC pairs latch on the low byte (T4).
