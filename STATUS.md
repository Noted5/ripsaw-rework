# STATUS

_Last updated: 2026-11-19, Phase 3 started (read-only probing done)._

## Current phase
**Phase 3 in progress. Milestone reached: the EDID is programmed and macOS now names the display "Razer Ripsaw"** (batch E, `docs/batches/E-edid.md`). **Batch P sent: the receiver is powered up and locked to the Mac's 1080p60 HDMI signal (1920 × 1080, HDMI mode, InfoFrames present).** **VX8897 confirmed present (answers at 0x30, outputs-enable registers at 0x00). Batch V exact packets ready for approval.** Batch F sent earlier: the card streams and the framing is confirmed on hardware. The picture is colour bars. Diagnosis: the INF shows the Ripsaw runs a board configuration (BoardIndex 1, scaler enabled) that our bring-up did not follow: the VX8897 output enable and PCA9539A port 1 pin 7 are missing. A second stream attempt gave no data (stream wedged after the first stall); a replug is needed for a clean test.**

## Phase 3 results (on the real card, 2026-11-19)
- Interface 0 claims from userspace libusb without root or any driver. **No DriverKit or system extension is needed.**
- The command channel works: EP 0x01 out, EP 0x81 in.
- FPGA version = **0x64**.
- PCA9539A GPIO expander answers with real register values. Port 0 pin 6 is the ADV7604 reset (active low): after the driver's reset pulse the **ADV7604 answers (IO 0xFB = 0x68)**. Pins 0/1 are a mode selection, not a reset (W1/W2 taught us that).
- The allowlist is enforced in code: an unlisted packet was refused before reaching USB (tested on the real device).
- **Stream parser (C, 21 tests) and overlapped USB reader done** (`ripsaw-parse` agrees with the Python scan).
- **Stream: confirmed** (batch F): EP 0x83 delivers correctly framed UYVY 1920-wide video. Content = colour bars (FPGA test pattern or no-input fallback, open). The stream stalled after 56 transfers with the slow probe reader.
- **HDMI pass-through is dark** (reported by the user): not set up yet.
- **Receiver: powered up and TMDS-locked** at 1920 × 1080 HDMI, 1 s after batch P (`docs/batches/P-power-up.md`).
- **EDID: loaded and served.** Readback 256/256 identical, status 0x7D = 0x01. macOS: display "Razer Ripsaw", vendor 0x06D8 (AVX), product 0x0013, EDID modes offered.
- Receiver status with the Mac's HDMI connected (before bring-up): TMDS clock and +5 V detected on port A, chip powered down (reset state), sub-map addresses already at the driver's values except IO 0xFC.
- Traffic sent so far: allowlisted reads P1, P2, P3a–f, the approved writes W1/W2 (once) and W3–W5 (once), batch E (once), batch P (once), and batch F (once) (`captures/transcripts/2026-11-19-*`). PCA9539A output port 0 is now 0x72 (power-on 0x31); an unplug restores the power-on state.

## Gate G1
- **Firmware/bitstream:** the driver uploads none. FX3 firmware and the FPGA bitstream load from onboard flash. Nothing has to be reproduced or carried. `INFERRED`, strong.
- **Stream format:** recovered. Framing `00 FF FF C0/C1/58` with checksummed headers (spec §7), default pixel format UYVY 4:2:2 (spec §7.6, §9).
- **Start-up sequence:** largely recovered. Transport (all bulk, EP 0x01/0x81/0x83), opcode map, chip I²C addresses, FX3 GPIO reset, FPGA register map and bring-up order, EDID write to ADV7604 0x6C plus hot-plug pulse, stream start/stop (spec §4, §5, §9).
- **ADV7604 bring-up:** recovered in order by emulating the driver's own init (no-signal path; spec §5.5). The HDMI-map values match ADI's published recommended settings (checked against the Linux `adv7604` driver).
- **Still `GUESSED` or missing:** the signal-present branch of the receiver's poll loop, VX8897's role, the meaning of FPGA reg 0x08, audio in the `58` block, HDCP and no-signal detection.
- **Feasibility:** unchanged or better. Nothing found so far blocks a userspace implementation over libusb.

## Decisions needing the user (before Phase 3 sends anything beyond reads)
- **003**: whether to allow one read-only flash read (`0E 02 07 FE 02 00`) to learn the board's DevConfig byte, or to use the driver's fallback value 3. Default: no flash read.
- 002 (made, for your information): the AT88 anti-clone check is skipped, as the vendor's own registry bypass does. Its opcodes stay banned.

## Phase 1 results so far (details in `docs/protocol-spec.md`)
- **No vendor control requests exist in the driver.** All commands are bulk packets on EP 0x01, replies on EP 0x81, video stream on EP 0x83 (`INFERRED` from pipe selection for a one-interface configuration).
- Command packets start with an opcode byte. I²C write and write-then-read on two buses (0x01–0x04) look like the main tool for talking to the chips.
- **Never-send opcodes:** 0x05–0x09 (AT88 security chip), 0x0D/0x15 (flash write), 0x0E/0x16 (flash read, only with approval), and any I²C access to 0xA0 (boot EEPROM).
- The HDMI receiver is the ADV7604. The EDID is written byte by byte to its EDID map (I²C 0x6C), followed by a hot-plug pulse on a PCA9539A GPIO.
- The FPGA is at I²C 0x20. Reg 0x00 is its version, so the first safe probe is the one-byte read `02 10 01 01 00` on EP 0x01, with the reply on EP 0x81.
- No firmware or FPGA bitstream is embedded in the driver: the only high-entropy region is the code signature. So the card configures itself from onboard flash (`INFERRED`). This is the good branch for Gate G1.
- The FPGA is a Lattice ECP3 (`INFERRED` from class name `CLFE3`).
- Stream framing is recovered from the parser: `00 FF FF C0` + 4-byte checksummed header, video payload, `00 FF FF C1` + 5-byte checksummed trailer, optional `00 FF FF 58` + length + data block (probably audio, `GUESSED`).
- The embedded "Razer Ripsaw" EDID (AVerMedia `AVX`, 1080p60 native) is found. The card serves **no** EDID until the host programs it (`OBSERVED` from the Mac's display side).

## User answers (2026-11-19)
- **No x64 Windows PC.** Phase 2 traces are not possible. Every protocol fact will be at best `INFERRED` from static analysis, and Phase 3 needs extra care. Practical alternative if this stalls: any x64 Windows PC running the card and sending video to the Mac over NDI/SRT.
- **HDMI sources:** this Mac's own HDMI output looped into the card (best for exact test patterns and modes), a Nintendo Switch 2, other consoles, a PC or laptop. Whether the Switch 2 uses HDCP is not yet tested.
- **No paid Apple Developer account; SIP stays on.** So the **OBS plugin is the main supported route**. A system-wide Camera Extension (QuickTime/Zoom) depends on what Apple allows without a paid account; that is checked in Phase 5 and is not promised. No DriverKit path.
- **Today:** the card is not listed in OBS or QuickTime. This matches the measurements.

## Proven (with evidence)
- The card enumerates as `1532:0D00`, "Razer Ripsaw", serial 201134600209, at **SuperSpeed 5 Gb/s** (`docs/device-enumeration.md`, `docs/raw/`).
- One interface, **class 0xFF**, 6 **bulk** endpoints (0x01/0x81, 0x02/0x82, 0x03/0x83), wMaxPacketSize 1024; 0x82 and 0x83 use 16-packet bursts. No isochronous endpoints. No UVC/UAC descriptors.
- No Apple or third-party driver is bound to the interface. macOS does not list the card as a camera or audio device (`system_profiler SPCameraDataType`, `ffmpeg -f avfoundation -list_devices true`).
- `re/input/` is a byte-identical copy of `Razer_Ripsaw_Driver/` (SHA-256 of the file list: `bc90c88a…794a` for both).
- The only request ever sent to the device: one standard GET_DESCRIPTOR(BOS) (`captures/transcripts/2026-11-19-descdump-bos.txt`).

## Not proven yet
- Whether `libusb_claim_interface` succeeds (Phase 3 step 1; not tried yet).
- USB bridge chip: Cypress FX3 is `INFERRED` (driver string `getHwInfoFromFX3Flash` plus enumeration without a bootloader PID). Not confirmed.
- Whether the FPGA bitstream is in onboard flash or uploaded by the host (Unknown 3, Phase 1).
- Endpoint roles (all `GUESSED`).

## Hazards found
- `Ripsawx64.sys` contains `CryptoAT88::ClearSecurityEEPROM`: code that clears an Atmel AT88 security EEPROM. Anything reached from it, and any FX3 flash access, is **never** allowed on the device.
- The card sits behind a GenesysLogic USB 3.1 hub shared with an Ethernet adapter. Fine for now. Must retest on a direct Mac port before 1080p60 throughput tests.

## Next
1. Emulate the driver's init with the INF registry values (BoardIndex 1, ENABLE_SCALER 1, SCALER_OP_MODE 2) to recover the exact PCA9539A port-1 and VX8897 sequence, then propose it as batch V (dry run, for review).
2. After a replug: run the whole approved bring-up from power-on (W1/W2, W3–W5, E, P), then batch V, then batch F with the overlapped reader, and parse whole frames.
3. HDMI pass-through: re-check after batch V.

## What the user must do
- Approve (or refuse) the batch V writes, `docs/batches/V-board-config.md` (V1: 2 GPIO writes; V2: VX8897 reset pulse + 2 VX8897 register writes). Then the full cold run follows.
- Decide on decision 003 (one read-only flash read, or not). No rush: it only matters at Phase 3 init.
- Later (Phase 3): move the card to a direct USB-C/USB 3 port on the Mac, without the hub. Keep the Mac's HDMI output connected.
