# Batch F2: other video modes (proposed, not approved)

## What the Mac can send (Ripsaw EDID, decoded 2026-11-20)
Progressive modes the EDID advertises: **1920×1080 at 60/50/30/25/24**, **1280×720 at 60/50**, 720×480p60, 720×576p50, 640×480p60. Interlaced: 1080i60/50, 480i, 576i (not supported here, see below). `OBSERVED`

## Mode detection (read-only, already allowed by R2)
From the driver's detection helpers (`0x480bc`, `0x43de8`, `0x44090`, `0x43b64`) and the live 1080p60 registers, `OBSERVED`:
- active width/height: HDMI 0x07–0x0A (live: 1920 × 1080)
- total line width: HDMI 0x1E[4:0]·0x1F (live: 0x898 = 2200)
- field total height in half-lines: HDMI 0x26·0x27 (live: 0x8CA = 2250 → 1125 lines)
- TMDS clock in MHz: HDMI 0x06, read twice and compared by the driver (live: 0x94 = 148)
- frame rate = TMDS / (total width × total height), rounded to 24/25/30/50/60. Live: 148 MHz / (2200 × 1125) = 59.8 → 60. Expected for the other EDID modes: 1080p30 74 / (2200 × 1125) = 29.9; 1080p24 74 / (2750 × 1125) = 23.9; 720p60 74 / (1650 × 750) = 59.8; 720p50 74 / (1980 × 750) = 49.8. `INFERRED`

## FPGA format (driver `CLFE3::SetVideoInputFormat`, codes `OBSERVED`, spec §9)
- reg 0x01 `LFE_VI_RES`: 0 640×480, 1 720×480, 2 720×576, 5 1280×720, 12 1920×1080
- reg 0x02 `LFE_VI_FR`: 0 60p, 2 30p, 3 50p, 5 25p, 6 24p
- frame size in the stream = width × height × 2 bytes (UYVY); the trailer's `c d` carries the height

## Proposed allowlist entries (exact packets, FPGA 0x20 → wire 0x10)
```
F2-RES: 01 10 01 01 VV   VV in {00, 01, 02, 05}   (0x0C is already F-RES)
F2-FR:  01 10 01 02 VV   VV in {02, 03, 05, 06}   (0x00 is already F-FR)
```
They are the driver's own values for these modes: volatile FPGA mode registers, set before each stream start in the same approved start sequence (format, flush, idle, work). No other register changes.

## Software changes (after approval)
- `rs_rx_read_mode()`: the detection above, plus pure functions mode → FPGA codes (unit-tested).
- Session: stream any supported progressive mode with frame size w × h × 2. A mode change shows up as a 2 s stall, and the restart picks up the new mode. Interlaced and unknown modes are reported ("unsupported mode") and retried, never streamed.
- OBS plugin: already takes width/height from each frame.
- Test: the user switches the Mac's Ripsaw display between 1080p60, 1080p30, 720p60 (and 720p50 / 1080p24 / 1080p25 if offered) in System Settings → Displays while a session runs. Pass: correct size and rate, recovery within 3 s of each change (quality bar).
