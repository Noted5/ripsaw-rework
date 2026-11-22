# Batch X1: does the Aux jack reach the TI codec's spare input? (test proposal)

Status: approved and implemented 2026-11-21, never run. **Withdrawn 2026-11-22: the allowlist rule, the `ripsawctl x1` command and the script were removed.** Premise: the console doesn't enter on LINE1 (see `docs/batches/V2-hdmi-volume.md`). LINE1 is probably the Aux jack itself, already mixed with HDMI. Check by ear first; this LINE2 test only matters if Aux turns out to be silent.

## Question
The Ripsaw has two 3.5 mm inputs: **Aux** (line in) and **Mic** (user, 2026-11-21). Can Aux be **mixed** with the console's HDMI audio on the card?

## What we know
- **TI TLV320AIC3101 codec (0x30), read 2026-11-21** (`captures/transcripts/2026-11-21-001302-aic3101-routing.txt`, R11):
  | reg | value | TI datasheet meaning (ti.com document viewer, page-0 register map) |
  |---|---|---|
  | 0x13 | 0x1C | LINE1L → left ADC: single-ended, **−4.5 dB**, left ADC powered |
  | 0x16 | 0x1C | LINE1R → right ADC: same, right ADC powered |
  | 0x11 | 0xFF | MIC2L/LINE2L → left ADC mix (bits 7–4) and MIC2R/LINE2R → left ADC mix (bits 3–0): both **not connected** |
  | 0x12 | 0xFF | MIC2L/LINE2L and MIC2R/LINE2R → right ADC mix: both **not connected** |
  | 0x15, 0x18 | 0x78 | LINE1 cross-routing: not connected |
  | 0x19 | 0x06 | MICBIAS bits 7–6 = 00: bias powered down |
  Level code (4 bits): 0000 = 0 dB, 0001 = −1.5 dB … 1000 = −12 dB, 1111 = not connected. `OBSERVED` (card + document)
- The console audio enters on **LINE1**: the codec feeds the CS42L73 input path, which the capture proved (G4, M1). The codec is configured by the driver's C1 start-up, which uses only LINE1. `OBSERVED`
- The PCA9539A port-0 audio switch (M1): position 0x71 = HDMI, 0x72 = "component". In 0x72 the capture carried analog noise (G4), which fits the Aux jack being behind that switch, i.e. *instead of* the console on LINE1. `INFERRED`, weak.
- Whether Aux is (also) wired to **LINE2** is unknown. The datasheet's "ADC PGA mix" wording means several connected inputs are summed in front of the ADC, but the text read does not state summing explicitly. `INFERRED`

## Proposed test writes (codec 0x30, wire 0x18, bus 0)
| step | packets | meaning |
|---|---|---|
| X1-on | `01 18 01 11 0F`, `01 18 01 12 F0` | LINE2L → left ADC at 0 dB, LINE2R → right ADC at 0 dB (cross paths stay disconnected) |
| X1-off | `01 18 01 11 FF`, `01 18 01 12 FF` | back to the values read (not connected) |
Nothing else changes: the console path (0x13/0x16), PGA gain and mic bias are untouched.

## Test procedure (with the user)
1. Console on, showing a **silent** screen (or game audio muted). The user's phone plays music into the **Aux** jack at a normal level.
2. Capture 5 s of audio with X1 off (baseline RMS), then 5 s with X1 on, then X1 off again. 48 kHz audio from the stream, as in earlier audio tests.
3. Result:
   - If the RMS jumps with X1 on and the user hears the phone in OBS, Aux is on LINE2 and **can be mixed** with the console.
   - If nothing changes, Aux is not on LINE2, and Aux is only available instead of the console (the PCA switch). In that case on-card mixing is not possible.

Guard: codec reg 3 = 0x91 and 0x13/0x16 = 0x1C (C1 applied); 0x11/0x12 read 0xFF before X1-on. Stop at the first unacknowledged write. X1-off is always sent at the end.

Risk: low. It turns on one analog input path into the codec's ADC at unity gain. The worst case is noise or a loud signal in the capture for a few seconds. The next codec reset (C1) also undoes it.

## If it works: the feature (a separate approval)
An "Aux input level" slider in OBS, from off (0xF) through −12 dB … 0 dB on 0x11 high nibble / 0x12 low nibble, kept separate from the console level.
