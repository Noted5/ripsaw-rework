# Study M2: mic / line-in mixing on the card (static study, nothing proposed)

Date: 2026-11-21. Status: **study only. No batch proposed and nothing sent.**

## Question
Can the card mix a microphone (or another analog source) from its 3.5 mm jacks into the HDMI audio, so the stream carries both without OBS's help?

## Evidence
- **Driver** (Ripsaw `Ripsawx64.sys`, own-words summary): the registry option `ANALOG_INPUT` (INF default 0 = line) is applied by `0x3c264`. It writes mixer register **0x14 bit 7 and bit 3** together: both 1 for "mic", both 0 for "line". The driver never sets them differently. `OBSERVED`
- **CS42L73 manual** (DS882, "ADC/Input Path Control, 14h", read via the manualsdir.com scan): bit 7 = **PGABMUX**, bit 3 = **PGAAMUX**, "selected input to PGA": 0 = LINEINA/LINEINB, 1 = MIC1/MIC2. Each input-path channel takes **one** analog source, line or mic. The input path can alternatively take a digital mic, but never two sources at once. Mic preamp and PGA gain are in 0x15/0x16 (+10/+20 dB preamp, PGA 0.5 dB steps). `OBSERVED` (document)
- **Correction (2026-11-22):** the next point is wrong. G4 ran before M1, so it only tells us that 0x45/46 is the analog 3.5 mm input. HDMI uses the digital "game" input (`docs/batches/V2-hdmi-volume.md`). On-card mixing of the jack with HDMI may therefore already happen.
- ~~**Card:** the HDMI audio reaches the mixer through that input path.~~ G4: muting ASP ← IP (0x45/46) silenced the capture, and the XSP inputs carry only zeros. It therefore arrives on the **line** side (0x14 = 0x00 since G2). `OBSERVED`

## Conclusion
- **On-card mixing of mic + HDMI audio is not possible** on this board. Selecting the mic switches the input path away from the HDMI audio, so the mic would *replace* it. The Windows driver has the same limitation: its "analog input" option is a selector, not a mixer. `INFERRED`, strong.
- What would be possible: a "mic instead of HDMI audio" mode (0x14 = 0x88 plus mic gain 0x15/0x16). It has little value: the user can add a mic in OBS, which mixes freely.
- Still unknown: what the board's two 3.5 mm jacks are (mic in, line in, headphone out?). If one is a **headphone output**, the mixer's headphone/line mixer (0x35/0x36, IP → HL) could get its own volume slider (a new batch).

## Recommendation
Add a microphone in OBS (Mac input or USB mic), not through the card.
