# Device enumeration on macOS (Phase 0, 2026-11-19)

All facts are `OBSERVED` unless labelled otherwise. Raw outputs are in `docs/raw/`:
- `ioreg-ripsaw-2026-11-19.txt`: `ioreg -p IOService -w0 -l -r -n "Razer Ripsaw@02230000"`
- `descdump-2026-11-19.txt`: `tools/descdump` (libusb 1.0.30, cached descriptors)
- `system_profiler-usb-2026-11-19.txt`: `system_profiler SPUSBHostDataType`

The only traffic sent to the device in Phase 0 was one standard `GET_DESCRIPTOR(BOS)` (bmRequestType 0x80, bRequest 0x06, wValue 0x0F00). Transcript: `captures/transcripts/2026-11-19-descdump-bos.txt`.

## Identity
| Field | Value |
|---|---|
| VID:PID | `1532:0D00` (Razer), matches the INF; no bootloader PID |
| Strings | Manufacturer "Razer", Product "Razer Ripsaw", Serial "201134600209" |
| bcdUSB | 0x0300 |
| bcdDevice | 0x0210 |
| Device class | 0x00/0x00/0x00 (per interface) |
| bMaxPacketSize0 | 9 (2^9 = 512 B, SuperSpeed EP0) |
| Configurations | 1 (bConfigurationValue 1, bmAttributes 0x80 bus-powered, MaxPower 50 → 400 mA) |

## Link and topology
- Negotiated speed: **SuperSpeed 5 Gb/s** (`UsbLinkSpeed = 5000000000`; libusb `LIBUSB_SPEED_SUPER`).
- Path: built-in XHCI bus 2 → **GenesysLogic USB3.1 hub `05e3:0626`** (0x02200000) → Ripsaw (0x02230000, port path 2.3). The same hub also carries a Realtek 4-port USB 3.0 hub and an ASIX AX88179A gigabit Ethernet adapter. So this is a hub or dock, not a direct port. Bandwidth is shared with those devices. Not a problem for enumeration. It is a risk for 1080p60 (≈249 MB/s) and must be retested on a direct port before Gate G2.
- Power allocated: 2 W (400 mA), equal to what the device asks for.

## Interface and endpoints
One interface, **class 0xFF (vendor-specific)**, subclass 0, protocol 0, one alt setting, 6 endpoints, all **bulk**, all wMaxPacketSize 1024, no streams:

| EP | Dir | Type | SS bMaxBurst | Role (GUESSED) |
|---|---|---|---|---|
| 0x01 | OUT | bulk | 0 (1 pkt) | command |
| 0x81 | IN | bulk | 0 (1 pkt) | command response |
| 0x02 | OUT | bulk | 0 (1 pkt) | ? |
| 0x82 | IN | bulk | 15 (16 pkts) | video or audio stream |
| 0x03 | OUT | bulk | 0 (1 pkt) | ? |
| 0x83 | IN | bulk | 15 (16 pkts) | video or audio stream |

There are no isochronous endpoints, so libusb's macOS isochronous limits do not apply (`INFERRED` from the descriptor).

No interface association, no UVC/UAC class-specific descriptors (config and interface `extra` are empty).

## BOS descriptor
- USB 2.0 Extension: bmAttributes 0x00000002 (LPM supported).
- SuperSpeed USB capability: bmAttributes 0x00, wSpeedsSupported 0x000E (full, high, super), bFunctionalitySupport 0, U1/U2 exit latency 0.

## Drivers bound
- Device nub `IOUSBHostDevice` has `AppleUSBHostCompositeDevice` (Apple's generic composite driver; it only sets the configuration and publishes interfaces).
- `IOUSBHostInterface@0` has **no child driver**. No kext, no dext is bound to it. `kmutil showloaded` shows no Razer/AVerMedia kext. The interface nub publishes the IOUSBLib user-client plug-in type, so userspace (libusb) should be able to open it. Claimability is not yet tested (`libusb_claim_interface` is Phase 3 step 1).

## Camera / audio visibility
- `system_profiler SPCameraDataType`: only "FaceTime HD Camera" and an iPhone Continuity camera. **The Ripsaw is not a camera on macOS.**
- ffmpeg AVFoundation device list: see the section below.

## Firmware-related hints (preview of Phase 1, strings only)
- `Device::getHwInfoFromFX3Flash` is in `Ripsawx64.sys`. `INFERRED`: the USB bridge is a **Cypress EZ-USB FX3**, booting its firmware from onboard SPI flash. This fits the enumeration: an unprogrammed FX3 shows up as `04B4:00F3`, but this one arrives as `1532:0D00` with 3 bulk endpoint pairs, before any host driver has run. So the USB firmware is very likely not uploaded by the host. Whether the FPGA bitstream is also local is still open (Unknown 3).
- `CryptoAT88::ClearSecurityEEPROM` and "Clearing Security EEPROM succeed": the driver has code to **clear an Atmel AT88 CryptoMemory chip**. This is exactly the kind of write that can permanently disable the card. It is on the never-send list, together with anything touching FX3 flash.

## Gate G0
**G0-B**: one vendor-specific interface (class 0xFF), bulk only, nothing binds to it, not visible as a camera. VID/PID matches the INF. See `STATUS.md`.

## With an HDMI source attached (2026-11-19, later)
Setup: this Mac's own HDMI port → Ripsaw HDMI IN, used as an extended display at 1920×1080 @ 60 Hz. No USB request was sent for any of this; everything below was read from macOS's display side.

- USB side: descriptors are byte-identical to the no-signal dump (`diff` clean). Still SuperSpeed, 400 mA, same location. `OBSERVED`.
- macOS (CoreGraphics, `tools/displaymodes/modes.swift`, output `docs/raw/display-modes-2026-11-19.txt`): external display has **vendor 0, model 0, serial 0**. Current mode **1920×1080 @ 60.0 Hz**. Offered modes are only 720×480@60, 720×576@50, 1280×720@50/60, 1920×1080@50/60. `OBSERVED`.
- DCP event log for that HDMI port (`docs/raw/hdmi-port-eventlog-2026-11-19.txt`): the latest `SetHints` for the Ripsaw has no product name, all-zero EDID UUID, and MaxW 1280 / MaxH 720 / 74.25 MHz, with no EDID bytes in the payload. An earlier event on the same port, from a different monitor, does carry real EDID bytes. `OBSERVED`.
- `INFERRED`: the card serves **no valid EDID** from power-up alone, and macOS fell back to a fixed set of CEA modes. This fits the driver's "EDID hot-plug handling" strings: the host driver probably loads the EDID into the HDMI receiver at start-up. So EDID programming (PROMPT Phase 3 step 4) is very likely a hard requirement, especially for consoles. The Mac is a forgiving source: it outputs 1080p60 even without an EDID, which makes it the right first test source.
- Not yet known: whether the HDMI receiver locks to the signal before host init (the LED behaviour would hint at this; the user has not reported it).
