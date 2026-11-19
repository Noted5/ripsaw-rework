# Batch P: receiver power-up and HDMI port A path (review)

Status: **approved by the user and sent, 2026-11-19. Worked.** (Result at the end.) Produced by `ripsawctl rxpower --dry-run` (transcript `captures/transcripts/2026-11-19-225725-rxpower.txt`: 43 one-byte reads, no writes).

## Goal
Take the ADV7604 out of power-down and set up its HDMI path on port A, so the receiver locks onto the Mac's 1080p60 signal and produces video for the FPGA. Success check (reads only, afterwards): `ripsawctl rxstatus` shows power on, TMDS clock + lock on port A, and an active size of 1920 × 1080.

Not in this batch: the FPGA (batch F), the EDID (already done in batch E), hot-plug, a second receiver reset, and interrupt setup (we poll status instead).

## Source and method
The 77 operations are the Windows driver's own receiver set-up, in its order, recovered by emulation (spec §5.5, trace lines 12–16, 29, 37–107). Table: `src/core/batch_p.c`. Each operation is a read-modify-write (`new = (old & ~mask) | bits`), planned against the values just read from the card. 41 operations change nothing on this card and are skipped, leaving **36 writes**.

## Initial values (guard: the send re-reads these 43 registers and refuses unless all are identical)
```
  i2c 0x68 reg 0x01 = 0x78
  i2c 0x68 reg 0x02 = 0x00
  i2c 0x68 reg 0x00 = 0x00
  i2c 0x40 reg 0x01 = 0x81
  i2c 0x40 reg 0x0C = 0x60
  i2c 0x40 reg 0x0B = 0x40
  i2c 0x40 reg 0x00 = 0x02
  i2c 0x68 reg 0x0D = 0x04
  i2c 0x40 reg 0x15 = 0xBE
  i2c 0x68 reg 0x3D = 0x00
  i2c 0x68 reg 0x3E = 0x74
  i2c 0x68 reg 0x4E = 0x3B
  i2c 0x68 reg 0x57 = 0x74
  i2c 0x68 reg 0x58 = 0x63
  i2c 0x68 reg 0x9D = 0x00
  i2c 0x68 reg 0x8D = 0x18
  i2c 0x68 reg 0x8E = 0x34
  i2c 0x68 reg 0x93 = 0x88
  i2c 0x68 reg 0x94 = 0x2E
  i2c 0x68 reg 0x96 = 0x00
  i2c 0x68 reg 0x48 = 0x00
  i2c 0x68 reg 0x14 = 0x3F
  i2c 0x68 reg 0x1A = 0x00
  i2c 0x44 reg 0xCF = 0x00
  i2c 0x4C reg 0x01 = 0x06
  i2c 0x4C reg 0x0C = 0x0D
  i2c 0x4C reg 0x12 = 0xFF
  i2c 0x4C reg 0xC8 = 0x00
  i2c 0x40 reg 0x07 = 0x40
  i2c 0x4C reg 0x02 = 0x00
  i2c 0x44 reg 0x85 = 0x03
  i2c 0x64 reg 0x40 = 0x83
  i2c 0x4C reg 0xC6 = 0x7F
  i2c 0x68 reg 0x03 = 0x18
  i2c 0x44 reg 0x69 = 0x00
  i2c 0x40 reg 0x03 = 0x00
  i2c 0x40 reg 0x04 = 0x62
  i2c 0x40 reg 0x30 = 0x88
  i2c 0x40 reg 0x05 = 0x2C
  i2c 0x40 reg 0x06 = 0xA0
  i2c 0x40 reg 0xDD = 0x00
  i2c 0x40 reg 0x08 = 0x14
  i2c 0x44 reg 0x41 = 0x02
```

## The 36 writes, in order
```
    0 WRITE 01 34 01 01 70   HDMI 0x01 mask 0x08 := 0x00
    1 WRITE 01 20 01 01 01   IO 0x01 mask 0x80 := 0x00
    2 WRITE 01 20 01 0c 40   IO 0x0c mask 0x20 := 0x00
    3 WRITE 01 20 01 0b 44   IO 0x0b mask 0x04 := 0x04
    4 WRITE 01 20 01 0c 42   IO 0x0c mask 0x02 := 0x02
    5 WRITE 01 20 01 01 06   IO 0x01 mask 0x0f := 0x06
    6 WRITE 01 34 01 0d 84   HDMI 0x0d mask 0x80 := 0x80
    7 WRITE 01 20 01 15 bc   IO 0x15 mask 0x02 := 0x00
    8 WRITE 01 20 01 15 b8   IO 0x15 mask 0x04 := 0x00
    9 WRITE 01 20 01 15 b0   IO 0x15 mask 0x08 := 0x00
   10 WRITE 01 20 01 15 a0   IO 0x15 mask 0x10 := 0x00
   11 WRITE 01 34 01 3d 10   HDMI 0x3d mask 0xff := 0x10
   12 WRITE 01 34 01 3e 39   HDMI 0x3e mask 0xff := 0x39
   13 WRITE 01 34 01 57 b6   HDMI 0x57 mask 0xff := 0xb6
   14 WRITE 01 34 01 58 03   HDMI 0x58 mask 0xff := 0x03
   15 WRITE 01 34 01 9d 01   HDMI 0x9d mask 0xff := 0x01
   16 WRITE 01 34 01 93 8b   HDMI 0x93 mask 0xff := 0x8b
   17 WRITE 01 34 01 94 2d   HDMI 0x94 mask 0xff := 0x2d
   18 WRITE 01 34 01 96 01   HDMI 0x96 mask 0xff := 0x01
   19 WRITE 01 34 01 48 06   HDMI 0x48 mask 0xff := 0x06
   20 WRITE 01 34 01 14 1d   HDMI 0x14 mask 0xff := 0x1d
   21 WRITE 01 34 01 1a 40   HDMI 0x1a mask 0xff := 0x40
   22 WRITE 01 22 01 cf 01   CP 0xcf mask 0xff := 0x01
   23 WRITE 01 26 01 01 2e   AFE 0x01 mask 0xff := 0x2e
   24 WRITE 01 26 01 0c 1f   AFE 0x0c mask 0xff := 0x1f
   25 WRITE 01 26 01 12 7b   AFE 0x12 mask 0xff := 0x7b
   26 WRITE 01 26 01 c8 40   AFE 0xc8 mask 0xff := 0x40
   27 WRITE 01 32 01 40 80   REP 0x40 mask 0xff := 0x80
   28 WRITE 01 22 01 69 10   CP 0x69 mask 0x10 := 0x10
   29 WRITE 01 22 01 69 30   CP 0x69 mask 0x20 := 0x20
   30 WRITE 01 20 01 03 80   IO 0x03 mask 0xff := 0x80
   31 WRITE 01 20 01 04 42   IO 0x04 mask 0xe0 := 0x40
   32 WRITE 01 20 01 08 34   IO 0x08 mask 0x30 := 0x30
   33 WRITE 01 20 01 08 3c   IO 0x08 mask 0x0c := 0x0c
   34 WRITE 01 20 01 08 3f   IO 0x08 mask 0x03 := 0x03
   35 WRITE 01 22 01 41 0a   CP 0x41 mask 0x18 := 0x08
```
(Packet `01 AA 01 RR VV` = I²C write to 7-bit address AA, register RR, value VV. AA 0x20 = IO, 0x34 = HDMI, 0x22 = CP, 0x26 = AFE, 0x32 = repeater.)

## Cross-check with the public Linux `adv7604` driver
| Write | Windows (this batch) | Linux | Meaning (Linux comment / ADI doc) |
|---|---|---|---|
| IO 0x0C | 0x60 → 0x42 | 0x42 | "Power up part and power down VDP" ✓ |
| IO 0x0B | 0x40 → 0x44 | 0x44 | "Power down ESDP block" ✓ |
| IO 0x15 | 0xBE → 0xA0 | 0xA0 | "Disable Tristate of Pins" ✓ (outputs to the FPGA enabled) |
| IO 0x00 / 0x01 | 0x02 / 0x06 | 0x02 / 0x06 | video standard / primary mode for HDMI ✓ |
| HDMI 0x00 | port 0 (A) | selected port | HDMI port select ✓ |
| HDMI 0x01 | 0x78 → 0x70 | 0x00 | TMDS termination: Windows enables port A only; Linux enables all ports |
| HDMI 0x3D, 0x3E, 0x57, 0x58, 0x93, 0x94, 0x96 | ADI values | same values | "ADV7604 Register Settings Recommendations" (DDC pull-up, TMDS PLL, equaliser) ✓ |
| CP 0xCF | 0x01 | 0x01 | "Power down macrovision" ✓ |
| CP 0x69 | 0x30 | 0x30 | "Enable CP CSC" ✓ |
| AFE 0xC8 | 0x40 | 0x40 | phase control for digital input ✓ |
| IO 0x03, 0x04 | 0x80, 0x42 | per output format | output bus format to the FPGA (OP_FORMAT_SEL, OP_CH_SEL). Exact encoding `INFERRED` |
| IO 0x08 | 0x14 → 0x3F | (Linux uses IO 0x14) | output drive strength, `INFERRED` |
| HDMI 0x0D bit 7, 0x48, 0x14, 0x1A, 0x9D; AFE 0x01, 0x0C, 0x12; CP 0x41 | Windows values | not set, or set differently | `INFERRED` board-specific; AFE writes only affect the analog path |
| repeater 0x40 | 0x83 → 0x80 | — | HDCP BCAPS (receiver capabilities). Changes capability flags only. HDCP stays in place: this does not strip or bypass protection |

## Risk
All writes go to volatile receiver registers. An unplug restores the power-on state (the EDID would need batch E again). The receiver starts driving its output pins towards the FPGA (IO 0x15). That is the normal operating state in both drivers. Worst realistic case: no lock, or garbage on the FPGA side, which we only read.

## Stop conditions
Guard mismatch: send nothing. Any write not acknowledged: stop immediately, send nothing more, report.

## After the batch (reads only)
`ripsawctl rxstatus` at once and again after 1 s. Expected: IO 0x0C = 0x42, TMDS clock detected and locked (IO 0x6A & 0xE0 = 0xE0), HDMI mode, 1920 × 1080.

## Result (2026-11-19 22:59, transcript `captures/transcripts/2026-11-19-225952-rxpower.txt`)
- Guard passed: all 43 registers equal to the dry run, and the plan was identical to the approved 36 packets. All 36 writes acknowledged, 0 refused.
- `rxstatus` straight after: power on (IO 0x0C = 0x42), TMDS clock detected but not yet locked (IO 0x6A = 0x71), HDMI mode, 1920 × 1080.
- `rxstatus` 1 s later (`2026-11-19-225952-rxstatus.txt`): **IO 0x6A = 0xF1, TMDS locked**; HDMI 0x05 = 0xF0 (HDMI mode, positive H and V sync, as CEA 1080p60 requires); active **1920 × 1080**; IO 0x60 = 0x03 (AVI and Audio InfoFrames received); cable/5 V detect on port A.
- EDID unaffected: repeater 0x77 = 0x01, 0x7D = 0x01. macOS still sees "Razer Ripsaw" at 1920 × 1080 @ 60 Hz.
