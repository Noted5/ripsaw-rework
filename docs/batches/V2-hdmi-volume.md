# Batch V2: volume sliders on the HDMI ("game") mixer input (proposal)

Status: **proposed, not approved.** Nothing new has been sent.

## Why V1 did nothing (user, 2026-11-22: "the volume sliders do not work at all")
- The OBS log shows the slider writes went out and were acknowledged (`2026-11-21 13-25-00.txt`, 21:06:58–21:07:09, capture down to 0 % = code 0x3F; transcript `transcript-2026-11-21-132501.txt`). `OBSERVED`
- **My mapping was wrong.** V1 targets 0x45/0x46 and 0x4D/0x4E, the mixer's **analog "external" input** (the driver's "PC external" / "TX external"). The evidence I used came from G4, which ran **before** M1 switched the audio mux to HDMI. At that time the only signal was the 3.5 mm input's noise, and muting 0x45/0x46 silenced it. The console's HDMI audio, which M1 later brought in, reaches the mixer on the **digital "game" input**: 0x47/0x48 to USB ("PC game") and 0x4F/0x50 to HDMI OUT ("TX game"). G3 left both at 0x00 (full level). `INFERRED`, strong: G4 (external = analog jack), M1 (HDMI appears only after the mux change), the driver's names, the CS42L73 mixer layout (input order IP, XSP, …).
- Consequences for earlier notes:
  - M2 said the HDMI audio uses the line input path. That is wrong: it was based on the same pre-M1 G4 result.
  - X1's premise ("the console enters on codec LINE1") is wrong for the same reason. LINE1 is the 3.5 mm jack's ADC, which already feeds the external input at full level in both directions. So **Aux is probably already mixed with the console today.** Check by ear: plug the phone into Aux and listen in OBS. The X1 LINE2 test is then not needed.
  - The existing V1 sliders are, in effect, **Aux/line-in level** sliders. They stay, renamed.

## Proposed writes (each needs approval before it goes on the allowlist)
- **V2-PC:** `01 4A 01 47 VV`, `01 4A 01 48 VV` (HDMI → USB capture)
- **V2-TX:** `01 4A 01 4F VV`, `01 4A 01 50 VV` (HDMI → HDMI OUT)

VV is limited to 0x00–0x3F (0 dB … −62 dB, 0x3F = mute), the same scale as V1. 0x00 (G3) and 0x3F (G2 init) are values the shipping driver already writes to these exact registers.

## Test (with the console on and its sound playing)
1. `ripsawctl` captures 3 s at each step: capture slider 100 %, 50 %, 0 %, then back to 100 %. The RMS must drop by about 6 dB at 50 % and reach exact zero at 0 %. This needs no listening.
2. Pass-through: with headphones on the Lenovo, the pass-through slider must change only the headphones.
3. Aux: phone into Aux. Check whether it's heard in OBS and whether the Aux sliders change it.

Guard: mixer answers (reg 0x00 read), PCA P1 = 0xCF. Stop at the first unacknowledged write.
Risk: low. These are digital attenuators the driver already sets to 0x00 and 0x3F, and they can't add gain. The worst case is a wrong level until the slider moves back or the card is replugged.

## OBS after approval
- "Console volume (capture)" and "Console volume (HDMI OUT)" → V2 registers.
- "Aux/line-in volume (capture)" and "(HDMI OUT)" → the V1 registers (unchanged).
