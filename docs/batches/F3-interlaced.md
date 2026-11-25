# Batch F3: interlaced input (1080i, later 480i / 576i) (proposal)

Status: **parked 2026-11-25: the user has no source that outputs 1080i. Nothing sent; EDID v1 unchanged. Resume when a PS5/PS4/PS3 or TV box is available.**

## What we know
- **FPGA codes** (driver `CLFE3::SetVideoInputFormat`, `OBSERVED` in code):
  - frame-rate register 0x02: 1 = 60i, 4 = 50i;
  - the resolution codes are the progressive ones: 12 = 1920 × 1080, 1 = 720 × 480, 2 = 720 × 576.
  - So 1080i60 is F-RES 12 plus FR 1. Neither FR 1 nor FR 4 is allowlisted yet.
- **Stream** (driver parser, spec §7.3, `OBSERVED` in code):
  - an interlaced source arrives as **one unit per field**;
  - header `flags` bit 0 = 0 means a field, and bit 7 says field 1 or field 2;
  - the expected unit size is half a frame (1920 × 540 × 2 bytes for 1080i).
  - Not yet seen on the card.
- **Receiver:** we already read the interlaced flag (HDMI 0x0B bit 5). Height and total lines are reported per field, so 1080i60 should read as 1920 × 540 at 60 (fields per second). `INFERRED`
- **480i / 576i:** HDMI sends these with every pixel doubled (1440 wide). Whether the receiver removes the doubling before the FPGA is unknown, so they come after 1080i works. `GUESSED`
- **Our EDID** offers no interlaced modes. A source only sends 1080i if the EDID lists it.

## Plan
1. **EDID "Ripsaw rework" v2:**
   - add VIC 5 (1080i60) and VIC 20 (1080i50);
   - remove VIC 61 (720p25, never seen) and VIC 1 (640 × 480 VGA). The block stays at 14 entries, so the HDMI address stays at 0x9F and batch E is unchanged;
   - 1080p60 stays first and native, so sources that pick the preferred mode keep 1080p;
   - new pinned hash; the v1 hash is kept, so an already-loaded card is still recognised.
2. **Allowlist F3:** `01 10 01 02 01` (FR := 60i) and `01 10 01 02 04` (FR := 50i). Only after a guard reads the receiver as interlaced at 1920 × 540.
3. **libripsaw:**
   - accept 1080i;
   - expect field-sized units with the field flag;
   - weave field 1 and field 2 into one 1920 × 1080 frame, so 1080i60 gives about 30 frames per second, each holding two fields;
   - tag the frame as interlaced. Tests with fake field streams.
4. **Plugin:** frames go to OBS as 1920 × 1080 at 29.97 / 25. On the first interlaced input, if the user hasn't chosen a deinterlace mode, OBS's deinterlacer is set to "Yadif 2x" with top field first. That gives smooth 60 / 50 images per second. The user can change it under OBS's right-click menu → Deinterlacing.
5. **Test on the card** with a source that outputs 1080i: check the field flags, the field order, the picture, and a switch back to 1080p.

## Needs from the user
- A source that can output 1080i:
  - **can:** PS5, PS4, PS3, many TV boxes, older consoles through HDMI;
  - **can't:** Nintendo Switch / Switch 2, which have no interlaced output modes; the Mac, which offers no interlaced modes (and its output is HDCP-encrypted).
- Approval of the EDID v2 pin and the two F3 packets.
