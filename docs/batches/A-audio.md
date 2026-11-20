# Batch A: FPGA audio input (proposal)

Status: **proposal, waiting for the user's approval.** Nothing in this file has been sent.

## Finding
- Live capture delivers every `58` side block with length 0, even with the Mac's audio routed to the "Razer Ripsaw" display (2026-11-20 02:42).
- The receiver is fine (reads 2026-11-20, `captures/transcripts/*-audio-status.txt`, no writes): audio PLL locked (HDMI 0x04 bit 0), audio sample packets detected (HDMI 0x18 bit 0), not muted (IO 0x65 bit 6 = 0), CTS = 148,500 and N = 6,144 (48 kHz at 148.5 MHz), I2S output 24-bit (HDMI 0x03 = 0x18), audio pins enabled (IO 0x15 = 0xA0). Bit meanings from the public Linux `adv7604` driver's status dump.
- The driver's audio capture pin, on entering the run state (`0x20c54`, `0x210a8`), calls `CLFE3::SetAudioInputFormat(mode 1 "fix to 32 bits", rate code (48 kHz → 2), size 0 (16-bit), channels 0 (2 ch), 0, endian flag)`. Of these, only the endian flag reaches the hardware: it writes **FPGA reg 0x07 := 0x00 (big-endian) or 0x0F** (`0x3ccbc`).
- The flag is `dev+0x4BC == 0`, with `dev+0x4BC = (registry AUDIO_ENDIAN == 1)`. The Ripsaw INF sets **`AUDIO_ENDIAN` = 0**, so the driver writes **0x0F**.
- We have never written FPGA reg 0x07. `INFERRED`: its power-on value is not 0x0F, and the FPGA does not pack audio into the side blocks until it is set (the value may act as an enable as well as the byte order).

## Proposal
| ID | Packet | Meaning | Source |
|---|---|---|---|
| A-FMT | `01 10 01 07 0F` | FPGA reg 0x07 := 0x0F (audio input format as the driver sets it for the Ripsaw) | `0x3ccbc`, INF `AUDIO_ENDIAN` = 0 |

Order: on an up card, before the stream start (as the audio pin's run state). Then `ripsawctl run 3` and check the side blocks: expected ≈ 800 samples per frame at 48 kHz, so 3,200 bytes (16-bit stereo) or 6,400 bytes (32-bit stereo) per video frame.

Optional read for approval: **P9** `02 10 01 01 07` (FPGA reg 0x07 before and after). The driver never reads this register; no state change expected (`INFERRED`).

## Risk
One FPGA register the driver writes on every audio start, with the value the INF selects. Volatile.
