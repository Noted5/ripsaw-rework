# Batch E: load the Ripsaw EDID into the receiver (review)

Status: **approved by the user and sent, 2026-11-19. Worked.** (Result section at the end.) Produced by `ripsawctl edid --dry-run re/extracted/edid_0x56e00.bin` (transcript `captures/transcripts/2026-11-19-224936-edid.txt`: guard reads only, no writes).

## Goal
The card currently serves an empty EDID: the ADV7604 EDID RAM reads all zeros (`2026-11-19-224754-edid-dryrun-reads.txt`). The Mac therefore sees a nameless display with fallback modes (`docs/device-enumeration.md`). After this batch the Mac should re-read the EDID and name the display "Razer Ripsaw", offering the EDID's modes. Consoles need this to output 1080p60.

## Steps (262)
| # | Packet(s) on EP 0x01 | Meaning | Evidence |
|---|---|---|---|
| 0 | `01 32 01 76 9F` | repeater map 0x76 := 0x9F, the EDID offset of the HDMI physical address (bit 8 of the location, 0x77 bit 6, stays 0) | Linux `adv7604`: `edid_spa_loc_reg` = 0x76, MSB mask 0x40 in 0x77. Offset 0x9F computed from the EDID's HDMI vendor block (`rs_edid_spa_location`, tested). **Differs from the Windows driver**, which writes 0xAC; this only affects ports B–D, which are unused. |
| 1–256 | `01 36 01 <off> <byte>` for off = 0x00…0xFF | EDID RAM (map 0x6C) := the 256-byte Ripsaw EDID, one byte per transaction | Windows `ADIAPI_TvInit` writes it exactly this way (spec §5.4, emulation trace). Each byte must equal the file whose SHA-256 is `e01e7501a633651b6a0fbc865ca1a128c55685ccc2572c38aa498b14502fab6b` (checked by the tool; the bytes are not in the repo). |
| 257 | `01 32 01 77 01` | repeater 0x77 := 0x01: enable EDID on port A (bits 3–0 = per-port enable, segment bit 4 = 0) | Linux `edid_enable_reg` = 0x77, mask 0x0F; Windows sets 0x77 bit 0 in `ADIAPI_TvInit` |
| 258 | reads `02 32 01 01 7D` (pattern R3) | wait up to 1000 ms for EDID status port A (0x7D bit 0) | Linux `edid_status_reg` = 0x7D, same 1000 ms limit |
| 259 | `01 74 01 02 76` | PCA9539A output port 0 pin 2 := 1 | Windows hot-plug pulse `0x153e4`: 0, wait 10 ms, 1, wait 100 ms, 0 |
| 260 | sleep 100 ms | pulse width | same |
| 261 | `01 74 01 02 72` | pin 2 := 0 (its power-on and normal state) | same |

## Guard (checked before step 0; on failure nothing is sent)
PCA9539A config port 0 = 0x00, output port 0 = 0x72 with pin 2 = 0; repeater 0x77 = 0x00; the EDID file passes the SHA-256 check and is a valid 256-byte EDID (header, both checksums, one CEA extension).

## After the batch (reads only)
1. Read all 256 EDID RAM bytes back (pattern R4) and compare with the file.
2. Read 0x7D (status).
3. On the Mac: `tools/displaymodes` should report a non-zero vendor/model for the external display and the EDID's modes; `system_profiler SPDisplaysDataType` should show the name.

## Risk
All writes go to volatile receiver registers and the GPIO expander. An unplug restores everything. Hot-plug pin polarity is `INFERRED` (pin 2 = 0 is the state in which the Mac already sees a display, so 1 is the "unplugged" level). If that is wrong, the Mac sees one short unplug/replug either way. Your extended display may flicker or rearrange its windows once.

## Stop conditions
Any write not acknowledged, or the status poll times out: stop, send nothing more, leave hot-plug as is, report.

## Result (2026-11-19 22:52, transcript `captures/transcripts/2026-11-19-225239-edid.txt`)
- Guard passed (PCA cfg0 0x00, out0 0x72, repeater 0x77 0x00). All 262 steps acknowledged, 0 packets refused.
- EDID RAM readback: 256 of 256 bytes equal to the image. Repeater 0x7D = 0x01 (port A EDID active).
- macOS re-read the EDID after the hot-plug pulse. `system_profiler SPDisplaysDataType` lists the display as **"Razer Ripsaw"** ("Television: Yes"). CoreGraphics reports vendor 1752 (0x06D8 = "AVX"), model 19 (0x0013), EDID UUID `06D81300-…`. The mode list now includes 1920×1080 and 1280×720 at 60/50/30/25/24 Hz (`docs/raw/display-modes-after-edid-2026-11-19.txt`, `docs/raw/spdisplays-after-edid-2026-11-19.txt`).
- Hot-plug polarity confirmed: pin 2 is active low through an inverter (1 = unplugged level). The pulse made the Mac re-read the EDID.
