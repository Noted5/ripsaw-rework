# 001: Gate G0 result is G0-B; continue to Phase 1

Date: 2026-11-19

## Context
PROMPT.md Phase 0 asks whether the Ripsaw is class-compliant (G0-A), vendor-only with nothing bound (G0-B), or enumerating oddly (G0-C).

## Evidence
- One interface, class 0xFF/0x00/0x00, 6 bulk endpoints, no class-specific descriptors (`docs/raw/descdump-2026-11-19.txt`).
- VID:PID 1532:0D00 as in the INF; no bootloader PID (`docs/raw/ioreg-ripsaw-2026-11-19.txt`).
- No driver on `IOUSBHostInterface@0`; not in `SPCameraDataType`; not in the ffmpeg AVFoundation device list (`docs/raw/ffmpeg-avfoundation-2026-11-19.txt`).

## Options
1. G0-A recipe (no driver): ruled out. No UVC/UAC interface exists, so OBS and QuickTime cannot see the card through any setting.
2. G0-C stop-and-ask: not needed. Enumeration matches the INF.
3. G0-B, continue to Phase 1 static analysis.

## Choice
Option 3, as the brief plans.

## Related findings that shape later phases
- The USB bridge is very likely a Cypress FX3 booting from onboard flash (`INFERRED`: the `getHwInfoFromFX3Flash` string plus the non-bootloader enumeration). So the host probably does not need to carry USB firmware.
- The driver contains `CryptoAT88::ClearSecurityEEPROM`. Any request reached from that code, and any FX3 flash access, is permanently excluded from the write allowlist.
- The card is connected through a GenesysLogic USB 3.1 hub shared with an Ethernet adapter. It must be retested on a direct port before throughput work.
