# STATUS

_Last updated: 2026-11-19, Phase 1 in progress._

## Current phase
Phase 0 done (**G0-B**). **Phase 1 (static analysis) in progress**: transport, command opcodes and stream framing are recovered; initialisation sequence, EDID write and pixel format are not yet. Gate G1 not decided yet.

## Phase 1 results so far (details in `docs/protocol-spec.md`)
- **No vendor control requests exist in the driver.** All commands are bulk packets on EP 0x01, replies on EP 0x81, video stream on EP 0x83 (`INFERRED` from pipe selection for a one-interface configuration).
- Command packets start with an opcode byte. I²C write and write-then-read on two buses (0x01–0x04) look like the main tool for talking to the chips.
- **Opcodes 0x0D, 0x0E, 0x15, 0x16 are a 24-bit-address memory interface shaped like SPI flash. They are on the never-send list.**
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
1. Phase 1, continued: trace the start-up sequence (which I²C writes go to which chip, in what order), how the EDID reaches the receiver, the FPGA register map (`CLFE3::ReadRegister`/`WriteRegister` → opcodes), the FPGA version read and "FPGA workaround", input detection, pixel format, and confirm or reject the audio guess. Then decide Gate G1.
2. No Windows capture guide for now (no x64 PC).

## What the user must do
- Nothing right now. Later (Phase 3): move the card to a direct USB-C/USB 3 port on the Mac, without the hub, and connect an HDMI source.
