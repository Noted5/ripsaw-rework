# Batch S1: picture adjustment on the card (brightness, contrast, saturation), proposal

Status: **approved by the user 2026-11-20, in code, verified on the card** (register round trip, plus the visible effect in OBS).

## Why
The Windows driver lets its app adjust brightness, contrast and saturation on the card. The registry keys are `HDMI_Brightness`, `HDMI_Contrast` and `HDMI_Saturation`, with INF defaults 0x00, 0x80 and 0x80. The ADV7604 does the adjustment in hardware (its CP block), before the picture reaches USB. The goal is to expose the same three sliders in the OBS source's properties.

OBS can already do this in software with a Color Correction filter. The card-side version costs no GPU and also changes the picture the card sends over USB. It also changes the HDMI pass-through (`OBSERVED`, user 2026-11-20): the ADV7513 transmitter is fed after the CP block. My earlier guess that the pass-through is unaffected was wrong.

## Evidence (static, Ripsaw driver, Ghidra project `~/Code/ripsaw-build/ghidra`, written in my own words) `OBSERVED`
All writes go to the ADV7604 **CP map** (I²C 0x44, wire address 0x22) through the driver's field-write helper (`0x4174c`: map, register, mask, shift, value):
| function | register | field | value |
|---|---|---|---|
| `ADIAPI_RxCpSetContrast` (`0x3f1f4`) | CP **0x3A** | whole byte | contrast, 0x80 = neutral |
| `ADIAPI_RxCpSetSaturation` (`0x3f298`) | CP **0x3B** | whole byte | saturation, 0x80 = neutral |
| `ADIAPI_RxCpSetBrightness` (`0x3f3a8`) | CP **0x3C** | whole byte | brightness, 0x00 = neutral (signed) |
| video-adjust enable (`0x3f1c4`) | CP **0x3E** | bit 7 (mask 0x80) | 1 = apply the three values above |
The driver adds a small per-mode offset to brightness and contrast (`GetBrightnessOffset` / `GetContrastOffset`, tables by input format). Those offsets are **not** part of this proposal: the plugin's neutral position sends the neutral values. Hue is listed in the registry, but the Ripsaw build has no hue write, so it is left out.

## Proposed steps (each needs approval before it goes on the allowlist)
1. **Read first (already allowed, R5 = CP map reads): done 2026-11-20** (`captures/transcripts/2026-11-20-234453-cp-adjust-read.txt`). CP 0x3A–0x3E = `80 80 00 00 00`: contrast and saturation neutral, brightness 0, hue 0, adjust off. `OBSERVED`
2. **S1-W, writes:**
   - `01 22 01 3A VV`, `01 22 01 3B VV`, `01 22 01 3C VV` for any VV (the slider value).
   - `01 22 01 3E 80` (adjust on) and `01 22 01 3E 00` (adjust off, the value read). No other 0x3E value is accepted.
3. **Test:**
   - Set brightness, contrast and saturation to visible values while the console shows a menu. The user compares the OBS preview and the Lenovo.
   - Return to neutral, check the picture against the earlier colour test, then switch the enable bit off.

Guard: the receiver is locked and the CP map answers the read. Stop at the first unacknowledged write.

Risk: low. These are image-processing registers that the shipping driver writes whenever the user moves a slider. They don't touch the HDMI link, EDID, HDCP or any memory. A wrong value only changes the picture until it is set back, or until the next power-on resets the chip.

## OBS integration after approval
- The source properties get "Card brightness / contrast / saturation" sliders, neutral by default. The session worker applies a change between polls and re-applies it after every bring-up, because the chip resets on power-on.
- When all three are neutral, the enable bit is switched off, so a default setup sends exactly what it sends today.

## Results (2026-11-20) `OBSERVED`
- `ripsawctl cpadjust 30 150 160 --send`, then `cpadjust 0 128 128 --send` (`captures/transcripts/2026-11-20-234650-s1-cpadjust.txt`): CP 0x3A–0x3E went `80 80 00 00 00` → `96 A0 1E 00 80` → `80 80 00 00 00`. 8 S1 writes, all acknowledged, 0 refused, and every read-back matches.
- OBS (log `2026-11-20 23-47-31.txt`): 31 slider changes were applied within about 100 ms each ("picture: brightness 0 contrast 128 saturation ..."), with 0 write errors. **The user confirmed that the sliders change the OBS picture.** Correction (user, later message): **they also change the Lenovo pass-through.** My earlier reading of the user's "Sliders work" button as "pass-through unchanged" was wrong. The user is fine with this behaviour.
