# Batch L2: card LED (FPGA PWM registers 0x80–0x89), proposal

Status: **approved by the user 2026-11-20 and tested on the card.** Results are at the end of this file.

## Evidence (static, Ghidra project `~/Code/ripsaw-build/ghidra`, written in my own words)
- All LED writes go through `CLFE3::WriteRegister` (`0x3c74c`). It is a 2-byte I²C write (register, value) to the FPGA's address (device field `+0x20`). This is the same FPGA write path as our approved FPGA writes (0x01, 0x02, 0x08). `OBSERVED`
- `CLFE3::HardwareInit` (`0x3c858`), right after the FPGA version read and SetVideoInputFormat, writes **0x87 := 3** and **0x89 := 3** ("SetPWMMode"). It then picks a start pattern from a device flag (`+0x564`): either the "slow blink, channel 2" pattern, or "channel 2 steady at 100". `OBSERVED`
- A KS property handler (`0x1f164`) lets the Windows app choose one of 12 LED presets by number. `OBSERVED`
- Nothing in these functions touches flash, EEPROM, the AT88 security chip or the firmware. They write only FPGA registers 0x80–0x89. `OBSERVED`

## How a pattern is built (`INFERRED` from the call pattern; meanings not yet proven on the card)
A pattern is up to 4 steps. Each step writes:
| reg | meaning (inferred) | values seen |
|---|---|---|
| 0x80 | high nibble = LED channel (1, 2, 3 = both, F = all); low nibble = step type (1 steady, 2 hold, 3 ramp) | 0x11 0x12 0x13 0x21 0x22 0x23 0x31 0xF1 |
| 0x81 | brightness, 0–100 | 0, 30, 70, 100 |
| 0x82 | ramp target brightness (ramp steps only) | 0, 70, 100 |
| 0x83:0x84 | step time in ms, high:low | 50, 200, 500, 1000 |
| 0x85 | ramp parameter (ramp steps only) | 2 |
| 0x86 | high nibble = steps in the pattern, low nibble = this step's index | 0x11, 0x21/0x22, 0x41–0x44 |
| 0x87, 0x89 | PWM mode, set once at init | 3 |

Which colour is channel 1 and which is channel 2 is **unknown** (`GUESSED`: the Ripsaw's red/other LED colours). Testing will show it.

## Driver presets (exact sequences, `OBSERVED`), with names inferred
| # | name | writes |
|---|---|---|
| P-off | all off | 80=F1 81=00 86=11 |
| P-both | both channels steady 100 | 80=31 81=64 86=11 |
| P-c1 | channel 1 steady 100 | 80=11 81=64 86=11 |
| P-c2 | channel 2 steady 100 | 80=21 81=64 86=11 |
| P-c1blink | ch1 blink 200 ms (0 / 70) | 80=12 81=00 83=00 84=C8 86=21, 80=12 81=46 83=00 84=C8 86=22 |
| P-c1fast | ch1 blink 50 ms (0 / 70) | as above with 84=32 |
| P-c2slow | ch2 off 500 ms / 100 for 1000 ms (driver's "no signal" start) | 80=22 81=00 83=01 84=F4 86=21, 80=22 81=64 83=03 84=E8 86=22 |
| P-c2fast | ch2 blink 50 ms (0 / 100) | 80=22 81=00 83=00 84=32 86=21, 80=22 81=64 83=00 84=32 86=22 |
| P-alt | 4 steps alternating ch1 / ch2 | the 20 writes of `0x3d15c` |
| P-c1breathe | ch1 ramp 0→70→0, 1 s each way | the 14 writes of `0x3d274` |
| P-c2breathe | ch2 ramp 0→100→0, 1 s each way | the 14 writes of `0x3d33c` |

## Proposed steps (each needs approval before it goes on the allowlist)
1. **R12 (read only):** read FPGA 0x80–0x89 to record the power-on state. Same read path as our other FPGA reads.
2. **L2-init:** 0x87 := 3, 0x89 := 3 (exactly HardwareInit).
3. **L2-test:** send the presets above one at a time, using only the exact driver sequences, a few seconds apart. The user says what colour or effect each one shows. Order: P-c1, P-c2, P-both, P-off, P-c2slow, P-c1breathe, P-c2breathe, P-alt.

Guard: FPGA version read answers as before. Stop at the first unacknowledged write. Afterwards the LED is left in a chosen preset, or P-c2 if nothing works.
Risk: low. These registers are written by the shipping driver on every start and from the Windows app at runtime, and they only drive LED PWM. If a pattern looks wrong, a replug restores the power-on red.

## After the test: OBS status on the LED (design, needs the test results first)
Only the driver's own presets are used, never new invented values. Mapping, adjusted to whatever colours the channels turn out to be:
- No signal / waiting: P-c2slow (the driver's own "no signal" pattern)
- Streaming 1080p: channel A steady
- Streaming 720p: channel B steady (or both)
- OBS recording: breathe
- OBS live streaming: fast blink
- Protected content (HDCP): P-alt

Implementation:
- libripsaw: `rs_session_set_led(preset)`. The session's worker thread owns the I²C bus and sends the queued preset between polls.
- OBS plugin: OBS frontend events (recording / streaming started and stopped).
- That needs `obs-frontend-api.h` from obs-studio 33.0.1. It is one small header, a separate download, and needs permission.

## Results on the card (2026-11-20) `OBSERVED`
- R12 (`captures/transcripts/2026-11-20-203934-ledread.txt`): FPGA version 0x64; LED registers 0x80–0x89 all read **00** at power-on. The solid red is the card's own power-on default, not a programmed pattern.
- L2 tour (`ripsawctl ledtour 6 --send`, `captures/transcripts/2026-11-20-203941-ledtour.txt`): init + 8 presets, every write acknowledged, 0 refused. Read-back afterwards: `22 64 00 00 C8 02 44 03 00 03` (the last step of the alternating preset is loaded).
- User: three colours, **red, green and yellow**, shown as steady, blinking and breathing (pulsating). After the tour the LED alternated green and red, which is the alternating preset.
- `led c1 --send` (`captures/transcripts/2026-11-20-204247-led-c1.txt`): user saw **red**.
- So **channel 1 = red, channel 2 = green, both = yellow**. The driver's own start patterns are therefore "green slow blink" (no signal) and "green steady" (signal present). `OBSERVED` for the colours; the driver mapping is from the static analysis.

## OBS integration verified (2026-11-20) `OBSERVED`
The plugin was installed with the agreed scheme (`rs_led_choose`, `src/core/led.c`; frontend events in `plugins/obs-ripsaw/src/plugin-main.c`). In OBS's log (`2026-11-20 22-48-32.txt`) the session went 1080p60 (22:48:34), then 720p60 (22:49:06), then 1080p60 (22:49:16). It recorded from 22:49:22 to 22:49:24, and stopped at 22:49:45 when OBS quit. The USB transcript (`~/Library/Logs/obs-ripsaw/transcript-2026-11-20-224833.txt`) shows 109 L2 writes and 0 refused. **The user confirmed every LED state matched:** green blink while connecting, steady green at 1080p, steady yellow at 720p, breathing red while recording, back to the mode colour after stopping, steady red after quitting OBS. Live streaming (fast red blink) and recording + streaming (alternating) were not tried; they use the same mechanism.
