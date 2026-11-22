# Batch V1: capture volume and pass-through volume (audio mixer at 0x94), proposal

Status: **approved by the user 2026-11-21; in code; register round trip verified. Does not change the console's volume (user, 2026-11-22).** Cause: these registers are the analog "external" (3.5 mm) input, not HDMI. My mapping relied on G4, which ran before M1 (HDMI audio mux). Correction and fix proposal: `docs/batches/V2-hdmi-volume.md`.

## Goal
Two sliders in the OBS source:
- **Capture volume**: the HDMI audio level that goes over USB into OBS and recordings.
- **Pass-through volume**: the HDMI audio level on HDMI OUT, which is what the user hears in the Lenovo's headphones.

They are independent. For example, the console can be quieter in the user's ears without changing the stream.

## Evidence
- **Chip and register map.** The board photo marks the mixer "42L73C". The Cirrus Logic CS42L73 user manual (DS882, §6.46 "Stereo Mixer Input Attenuation, 35h–54h", read via the manualsdir.com scan, pages 118–119) defines each register in 0x35–0x54 as a 6-bit attenuation: **0x00 = 0 dB, 1 dB steps to 0x3E = −62 dB, 0x3F = mute**. It also defines the soft-ramp option MXR_SFTR_EN, which this batch does not change. `OBSERVED` (document)
- **This matches the card:**
  - Power-on value 0x3F everywhere, and the driver's init first sets every gain to 0x3F (mute) (G1/G2).
  - G4 step 1: 0x45/0x46 := 0x3F made the capture **exact digital zero**, and G3's 0x00 gave full level.
  - Every G2 gain register lies inside 0x35–0x54.
  `OBSERVED` (card)
- **Which register is which**, from the manual's table, with our earlier names:
  | register | manual | our name (driver INF) | carries |
  |---|---|---|---|
  | **0x45 / 0x46** | ASP mixer, Input Path L/R (`ASPA_IPA_A` / `ASPB_IPB_A`) | PC external volume | HDMI audio → USB capture (proved by G4) |
  | **0x4D / 0x4E** | VSP mixer, Input Path L/R (`VSPA_IPA_A` / `VSPB_IPB_A`) | TX external volume | HDMI audio → HDMI OUT (`INFERRED` from the driver's name "TX" and the same input path; the test will confirm) |
  The "game" registers (0x47/48, 0x4F/50, XSP inputs) carry only zeros on this board (G4) and stay as they are.

## Proposed writes (each needs approval before it goes on the allowlist)
- **V1-PC:** `01 4A 01 45 VV`, `01 4A 01 46 VV`
- **V1-TX:** `01 4A 01 4D VV`, `01 4A 01 4E VV`

with **VV in 0x00–0x3F** only (0 dB to −62 dB, or mute). Values 0x40–0xFF are refused: the upper two bits are not part of the field. Left and right always get the same value.

Mapping in OBS: a 0–100 % slider. 100 % = 0x00 (0 dB, today's level), 0 % = 0x3F (mute). In between, attenuation = round(−20·log10(p/100)) dB, clamped to 62: 50 % ≈ −6 dB, 25 % ≈ −12 dB, 10 % = −20 dB, 1 % = −40 dB. The default is 100 %, so nothing changes unless the user moves a slider.

## Test
With music or console audio playing, the user moves each slider:
- Capture volume changes the OBS level meter, not the headphones.
- Pass-through volume changes the headphones, not the OBS meter.

The capture level is also measured from the stream: RMS at 100 % vs 50 % should differ by about 6 dB.

Guard: the mixer answers (reg 0x00 readable) and PCA port 1 = 0xCF (out of reset). Stop at the first unacknowledged write.

Risk: low. These are the same registers G2/G3/G4 already write (approved values 0x00 and 0x3F), now with the values in between. They are digital attenuators in the mixer and can't add gain beyond 0 dB. The worst case is an unexpected level, fixed by moving the slider back or replugging.

## Implementation after approval
- libripsaw: `rs_session_set_volume(s, capture_pct, passthrough_pct)`, applied by the worker within 100 ms and re-applied after every bring-up (power-on resets the mixer to the driver's levels).
- OBS: two sliders in the source properties, default 100 %.

## Results (2026-11-21) `OBSERVED`
- `ripsawctl volume 50 25 --send`, then `volume 100 100 --send` (`captures/transcripts/2026-11-21-000116-v1-volume.txt`): mixer 0x45/46/4D/4E went `00 00 00 00` → `06 06 0C 0C` (−6 dB capture, −12 dB pass-through) → `00 00 00 00`. All writes acknowledged, 0 refused, read-backs match. The final 0x00 writes are labelled G3 in the transcript (same bytes as the approved G3 entries).
- Still to check: the capture slider moves only the OBS meter, and the pass-through slider moves only the headphones.
