# Batch C: is the HDMI IN CEC line wired? (proposal)

Status: **R13 and C2 approved by the user 2026-11-25 ("Approve both"). C1 run. Corrected C2 (power 3F/3E, guard on the exact C1 values) approved by the user 2026-11-25 ("Approve corrected").**

## What we know
- The Razer driver has no CEC code: no "CEC" string in `Ripsawx64.sys` or the `.ax` files (case-sensitive search, 2026-11-25). `OBSERVED`
- The ADV7604 has a CEC controller. Its register map has an I²C address set by IO 0xF4. On the card, IO 0xF4 = **0x80** (R1 read, `captures/transcripts/2026-11-25-143801-cec-io-reads.txt`). So the CEC map answers at 8-bit 0x80 (wire byte 0x40). `OBSERVED`
- On the card, the CEC interrupt registers IO 0x4D, 0x4E and 0x50 all read 0x00. Nothing is enabled. `OBSERVED`
- Register layout, from the Linux `adv7604.c` driver (public source, read 2026-11-25, in my own words). All are `INFERRED` for this board:
  - **Power:** CEC 0x2A bit 0 = power up.
  - **Reset:** writing 0x01 to CEC 0x2C is a soft reset.
  - **Transmit:** CEC 0x11 bit 0 = transmit enable; 0x00–0x10 are the transmit buffer and length.
  - **Logical address:** set by CEC 0x27–0x29.
  - **Receive:**
    - CEC 0x26 bit 0 = receive enable, and writing it again re-arms the receiver for the next frame;
    - CEC 0x25 bits 0–4 = received length;
    - CEC 0x15 onwards = the received bytes.
- Whether the HDMI IN socket's CEC pin is connected to the ADV7604 on this board is **unknown**. A register can't tell us; only a received frame can.

## Proposal
### C1: reads only (new rule R13)
- **Packets:** `02 40 01 01 RR`, with RR = 0x00–0x2F. These are one-byte reads of the CEC map (0x80).
- **Purpose:** confirm the map answers, record its power-on values, and use them as guards for C2.
- **Risk:** reads only.

### C2: listen only, never transmit (new rule C)
Exactly these packets, each sent only after the guard reads match:

| Step | Packet | Meaning |
|---|---|---|
| guard | read CEC 0x2A, 0x11, 0x26, 0x27 | must be the C1 power-on values (expected 0x00) |
| C-PWR | `01 40 01 2A 01` | CEC block power up |
| C-RX | `01 40 01 26 01` | receive enable (also re-arms after each frame) |
| poll | read CEC 0x25 every 50 ms for up to 120 s | frame length; when it is non-zero, read 0x15 onwards (R13) and send C-RX again |
| C-RXOFF | `01 40 01 26 00` | receive off |
| C-OFF | `01 40 01 2A 00` | CEC block power down (its power-on state) |

These are left out on purpose:
- **No logical address** (0x27–0x29 stay 0). The card then never acknowledges a message, so it stays invisible on the CEC bus. It can only see broadcasts, which every CEC device receives.
- **No transmit:** 0x00–0x12 are never written.
- **No soft reset**, and **no IO-map interrupt writes**: we poll instead.

**What you do:** with the console on HDMI IN and its HDMI-CEC option on, turn the console off and on during the 120 s. Consoles normally send broadcasts at power-on ("Report Physical Address", "Active Source").

**Result:**
- **A frame arrives:** CEC is wired. The ripsawctl output shows the bytes, e.g. `4F 84 10 00 04` = playback device 1 reports physical address 1.0.0.0.
- **Nothing in 120 s with the console's CEC on:** probably not wired. We stop there.

**Risk:**
- **Low.** The CEC block is separate from video and audio.
- **Nothing persists:** power down at the end restores the power-on state, and a replug resets the whole chip.
- **Nothing reaches the console:** the card never drives the CEC line. Without a logical address it doesn't acknowledge, and transmit stays off.
- **Uncertain step:** that 0x2A/0x26 behave on this exact chip as Linux describes is `INFERRED`. If a guard read differs from the expected value, nothing is written.

## What CEC would allow if it is wired (later, separate approval)
- Tell when the console turns on or off, for status screens or for starting and stopping capture.
- Show the card as "Ripsaw rework" in the console's device list. That needs a logical address and transmitting, so it is a later batch.

## C1 result (2026-11-25 14:41, `captures/transcripts/2026-11-25-144142-cec-c1-read.txt`)
- 48 R13 reads, all OK, 0 refused. **The CEC map answers.** `OBSERVED`
- Power-on values: all registers are 00 except these. `OBSERVED`

  | Register | Value |
  |---|---|
  | 0x12 | 13 |
  | 0x13 | 57 |
  | 0x27 | **10** |
  | 0x28 | **FF** |
  | 0x29 | 0F |
  | 0x2A | **3E** |
  | 0x2B | 07 |
  | 0x2D | 0F |
  | 0x2E | BB |
  | 0x2F | 0E |

- **Differences from the proposal:**
  1. **0x2A = 0x3E, not 0x00.** Only bit 0 (power) is clear. Writing 0x01 would also clear bits 1–5, whose meaning is unknown. Linux only sets bit 0. **Correction:** C-PWR `01 40 01 2A 3F` (power-on value plus bit 0) and C-OFF `01 40 01 2A 3E` (back to the exact power-on value).
  2. **0x27 = 0x10 and 0x28 = 0xFF.** Address slot 0 is enabled with logical address 15 (0xF). That is the chip's own reset default, not ours. Address 15 is the broadcast / "unregistered" address, and nobody sends a direct message to it. So the filter matches only broadcasts, and CEC devices never acknowledge broadcasts (`INFERRED` from the CEC rules). It is probably what lets the chip receive broadcasts at all. The guard in the proposal (0x27 bits 4–6 = 0) would have stopped here. **Correction:** the guard requires exactly the C1 values for 0x11, 0x26, 0x27, 0x28, 0x29 and 0x2A, and 0x27–0x29 are still never written.

## C2 run (2026-11-25 14:43–14:48, `captures/transcripts/2026-11-25-144348-cec-c2-listen.txt`, sha256 9c274f3e9d1b6298…)
- **Guard:** passed (exact C1 values).
- **Sent:** C-PWR 3F, C-RX 01, then C-RXOFF 00 and C-OFF 3E. One of each, 4 writes in total, all OK, 0 refused.
- **Afterwards:** the CEC map reads back exactly the C1 values. `OBSERVED`
- **Result: 0 frames in 300 s.** CEC 0x25 stayed 0. `OBSERVED`
- **Not settled yet:**
  - whether the console was switched off and on with its HDMI-CEC option on during the window (ask the user);
  - whether this chip receives broadcasts with the default filter and without the soft reset (`INFERRED` only).
- So "not wired" is **not** proven yet.
- **User (2026-11-25):** the console's HDMI-CEC option was on, and it was switched off and on during the window. So a wired line plus a working receiver should have shown at least one broadcast. Two explanations are left:
  - (a) the line isn't wired;
  - (b) the console sent no broadcast, because it first polls for a TV (logical address 0), nobody answered, and it gave up. Some sources do this. `GUESSED`.
- Listening can't tell (a) from (b).

## C3 proposal: one CEC "poll" of the console (needs approval)
A **poll** is a one-byte CEC frame that contains only an address header. Every CEC device sends polls when it starts, to see which addresses are taken. The receiving device only acknowledges it, and does nothing else. If the console acknowledges our poll, the line is wired. That is a definite answer.

| Step | Packet | Meaning |
|---|---|---|
| guard | the C2 guard, plus 0x10 = 00 and 0x12 = 13 | the C1 values |
| C-PWR | `01 40 01 2A 3F` | as in C2 |
| C-TXB | `01 40 01 00 F4` (then `… 00 F8` for a second try) | header: from 15 (unregistered) to 4 (playback device 1), then to 8 (playback device 2) |
| C-TXL | `01 40 01 10 01` | length 1 (header only = poll) |
| C-TXGO | `01 40 01 11 01` | send once. Retries stay at the chip default (0x12 = 0x13, not written) |
| watch | read CEC 0x11 and 0x14 (R13) and IO 0x4D (R1) for 500 ms | whether the console acknowledged it, or how many no-acknowledges there were |
| C-TXOFF | `01 40 01 11 00` | transmit off (power-on value) |
| C-OFF | `01 40 01 2A 3E` | as in C2 |

- **Why from 15 to 4/8:** 15 is the "unregistered" sender address, which any device may use without claiming an address. 4 and 8 are where a console puts itself.
- **Risk:** the console sees two polls, the same as any TV or soundbar sends at power-on. No command is sent, and nothing is claimed.
- **Reading the result:**
  - an acknowledge (transmit finishes without a no-acknowledge count) means the line is wired;
  - no-acknowledges on both addresses with the console on point to "not wired";
  - which bits show this (0x14 counters, IO 0x4D) is `INFERRED` from Linux.

## C3 run (2026-11-25 14:51, `captures/transcripts/2026-11-25-145126-cec-c3-poll.txt`, sha256 21e7e0e6640285c2…)
- **Guard:** passed.
- **Sent:** exactly the 10 approved writes (C-PWR, then for 4 and for 8: C-TXB, C-TXL, C-TXGO, C-TXOFF, then C-OFF), all OK, 0 refused. The receiver stayed TMDS-locked.
- **What the chip showed, for both polls, for the full 500 ms:** CEC 0x11 = 01 (transmit still on), 0x14 = 00, IO 0x4D = 00. **No change at all.** A poll takes about 30 ms on the wire. `OBSERVED`
- **Afterwards:** C1 values, except that the transmit buffer still holds F8 and length 01. Those two registers have no approved way back to 00, but with the block powered down they do nothing, and a replug clears them.
- **Reading: inconclusive.** The chip gave no sign that the frame went out:
  - no completion and no counters;
  - IO 0x4D probably latches only when its interrupt mask (IO 0x50) is set, and we didn't set it;
  - so "acknowledged", "not acknowledged" and "transmitter never started" all look the same here. `INFERRED`
- **Next possible step (not proposed yet):** set the CEC interrupt mask on the IO map (0x50) so the result latches. That is an IO-map write next to the video interrupts. Given CEC's small benefit, I recommend stopping CEC here unless the user wants it.

## C4 proposal: let the result latch (needs approval)
**Facts:**
- IO 0x40, 0x41 and 0x4C–0x51 all read 0x00 now (R1, `captures/transcripts/2026-11-25-145243-cec-c4-ioreads.txt`). `OBSERVED`
- The Razer driver's interrupt setup writes IO 0x4F = 00 and 0x50 = 00, so it keeps the CEC masks off. It also sets other masks (0x46 = 0x10 at one point, later 0x00), and it polls IO 0x41 instead of using an interrupt pin (emulator trace, spec §5.5 item 9). `OBSERVED`
- Layout, from Linux `adv7604.c` (`INFERRED`):
  - the CEC interrupt block is IO 0x4C raw, 0x4D status, 0x4E clear and 0x50 mask (INT1);
  - bits: 0 = transmit done and acknowledged, 1 = arbitration lost, 2 = retries used up (no acknowledge), 3 = frame received;
  - on the ADV7604 the bit order of the clear register is reversed relative to status;
  - status bits are valid only while their mask bit is set.

**Packets:**

| Step | Packet | Meaning |
|---|---|---|
| guard | IO 0x4C–0x50 = 00, CEC map = C1 values (transmit buffer 00 or the F8/01 left by C3) | |
| I-MASK | `01 20 01 50 0F` | CEC interrupt mask on, all 4 CEC events |
| C-PWR | `01 40 01 2A 3F` | as before |
| poll to 4, then to 8 | C-TXB4/8, C-TXL, C-TXGO, C-TXOFF (as in C3) | watch IO 0x4C, IO 0x4D and CEC 0x14 for 500 ms each |
| listen 60 s | C-RX, then C-RXOFF (as in C2) | the user switches the console off and on; watch IO 0x4D bit 3 and CEC 0x25 |
| I-CLR | `01 20 01 4E 0F` | clear the latched CEC status bits |
| I-MASK0 | `01 20 01 50 00` | mask back to 00 (the power-on value, and the driver's value) |
| C-OFF | `01 40 01 2A 3E` | as before |

**How to read the result:**
- bit 0: a console acknowledged, so the line is **wired**;
- bit 2 with no-acknowledge counts in 0x14: nobody answered;
- bit 1: something is wrong on the line;
- still nothing with the mask on: the CEC engine isn't running on this board, and CEC stops.

**Risk (low to moderate):**
- With the mask on, a CEC event also drives the ADV7604's INT1 pin. Where that pin goes on this board is unknown. The Windows driver polls instead of using it, which suggests nothing on the card depends on it (`INFERRED`).
- The mask is on for about 70 s, and it is cleared and turned back off at the end.
- The video interrupt masks (0x46, 0x4B, 0x5F, …) are not touched.
- A replug resets everything.

## C4 run (2026-11-25 14:55:26–14:57:28, `captures/transcripts/2026-11-25-145526-cec-c4-probe.txt`, sha256 bbe1c64496a2f46d…)
- **Guard:** passed.
- **Sent:** only approved writes, 15 in total, 0 refused:
  - I-MASK, C-PWR;
  - for 4 and for 8: C-TXB, C-TXL, C-TXGO, C-TXOFF;
  - C-RX; then C-RXOFF, I-CLR, I-MASK0, C-OFF.
- **With the CEC interrupt mask on:**
  - **Both polls:** IO 0x4C (raw) and 0x4D (status) stayed 00 for 500 ms each, and CEC 0x14 stayed 00. No acknowledge, no no-acknowledge, no arbitration loss. `OBSERVED`
  - **Listen:** 120 s, about 23,000 reads. 0 frames, and no receive status. `OBSERVED`
- **Afterwards:** IO 0x4C–0x50 = 00, and the CEC map is back to its earlier values (the transmit buffer still holds F8/01 from C3).
- **Conclusion:** `INFERRED` (the register meanings come from Linux).
  - With the mask on, every possible outcome of a transmit (acknowledged, not acknowledged, line fault) should have latched a status bit. None did, so the CEC engine never ran a transmission.
  - Together with C2 and the receive silence here: **CEC doesn't work on this board as set up.** Most likely the HDMI IN CEC pin, or the CEC clock, is not connected to the ADV7604. This fits the Razer driver having no CEC code at all.
  - **CEC work stops here.** The rules R13, C, C3 and C4 stay in the allowlist for reference, but nothing uses them outside `ripsawctl cec*`.
