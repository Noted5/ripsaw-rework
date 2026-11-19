# STATUS

_Last updated: 2026-11-19, end of Phase 0._

## Current phase
Phase 0 is done. **Gate G0 = G0-B** (vendor-specific interface, nothing binds). Waiting for the user's answers to the batched G0 questions before Phase 1 is scoped.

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
1. Phase 1: install Ghidra + JDK (`brew install --cask ghidra`, `brew install openjdk@21`), import `re/input/Ripsawx64.sys`, catalogue every URB / control and bulk command, start `docs/protocol-spec.md`.
2. Write `docs/windows-capture-guide.md` if an x64 Windows PC is available.

## What the user must do
- Answer the G0 questions (Windows PC, HDMI source, Apple Developer account, SIP stance, current OBS behaviour).
