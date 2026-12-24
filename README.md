# Razer Ripsaw on macOS (Apple silicon)

Native, userspace support for the Razer Ripsaw HD capture card (RZ20-0178, USB `1532:0D00`) on Apple-silicon Macs. The card's Windows driver cannot run on macOS. This project re-implements the card's USB protocol in C over libusb, from static analysis of the driver. It is an independent interoperability implementation, not affiliated with Razer or AVerMedia (see `NOTICE`).

## What works (tested on the real card, 2026-11-20)
- **Video capture**: 1920×1080 at 60 fps, UYVY. 10-minute run: 0 dropped frames, 0 USB errors. 50/50 clean stop/start cycles.
- **Audio capture**: the HDMI source's audio, 16-bit stereo 48 kHz.
- **HDMI pass-through** (HDMI OUT to a monitor): picture with correct colours and HDMI audio. It recovers by itself after the monitor is switched off and on.
- **OBS Studio** (33.0.1): source "Razer Ripsaw" with picture and audio.
- **Card LED shows the state** in OBS: red = idle, green blinking = waiting for signal, green = 1080p, yellow = 720p, red breathing = recording, red fast blinking = live streaming, red/green alternating = both, red blinking = HDCP-protected input.
- **Status screens** instead of black: NO SIGNAL, SIGNAL OUT OF RANGE (shows the detected mode), CONNECTING..., PROTECTED CONTENT, CARD NOT FOUND. Short stalls keep the last frame, and audio gaps are filled with silence.
- **OBS source settings:** capture volume and pass-through (HDMI OUT) volume, card brightness, contrast and saturation (applied on the card, so HDMI OUT changes too), colour range and space, LED status on or off, status screens on or off, hold frame on stalls, HDMI OUT supervision.
- **System-wide camera** through OBS Virtual Camera: picture verified in QuickTime Player and Photo Booth.
- One-command bring-up from power-on in about 3.5 s.

## Known limitations
- **HDCP:** protected input is never captured. libripsaw shows a "PROTECTED CONTENT / HDCP" frame instead. macOS HDCP-encrypts its output to this card on every connect, so a Mac cannot be a capture source. Pass-through to a monitor is unaffected.
- **Some sources:** with a Nintendo-console dock as source (same cable as the clean Mac tests), the card mis-frames a few frames per minute (it flags them; they are dropped) and stalls about every few minutes (automatic recovery in about 1.2 s). Use HDMI pass-through for playing. It is unaffected and adds no delay.
- **USB hub matters:** with the console dock, one hub lost 7.6 frames per minute and another 0.5 (measured, `docs/test-report.md`). If you see stutters, try another USB 3 hub or port.
- 720p, 1080p50/30/24 tested; 480p/576p not tested (no source available); interlaced modes are refused.

## Not done / not tested yet
- 480p/576p modes (no source available).
- A 30-minute zero-drop run with a source other than the console dock (the Mac can't be a source because of HDCP).
- Our own "Razer Ripsaw" camera device. That needs a paid Apple Developer membership (decision 011). Use OBS Virtual Camera instead (below).

## Requirements
- Apple-silicon Mac, Homebrew `libusb` and `cmake`.
- For OBS: OBS Studio 33.x, plus the libobs 33.0.1 headers and SIMDe v0.8.2 headers in `~/Code/ripsaw-build/` (see `docs/decisions/009-libripsaw-and-obs-plugin-build.md`).
- **On a new Mac, `scripts/setup-mac.sh` installs and downloads all of this, then builds and runs the tests.**
- The EDID is built in ("Ripsaw rework", decision 021). The Razer EDID file in `re/extracted/` is optional. It is never committed.
- Working from another computer (Mac or Windows): `docs/other-computers.md`.
- Windows port (in progress): `docs/windows-port.md`.

## Build and use
```bash
cmake -S . -B ~/Code/ripsaw-build/main && cmake --build ~/Code/ripsaw-build/main
scripts/ripsaw-up.sh                         # bring the card up (video, audio, pass-through)
~/Code/ripsaw-build/main/ripsawctl session 10  # stream 10 s through libripsaw, print counters
```

## OBS plugin
```bash
scripts/install-obs-plugin.sh    # quit OBS first; builds, installs, signs ad-hoc
scripts/uninstall-obs-plugin.sh  # removes it again
```
Then in OBS: Sources → + → **Razer Ripsaw**. No `sudo` and no System Settings change are needed. Only one program can use the card at a time (OBS or `ripsawctl`).

## System-wide camera (QuickTime, Zoom, Safari, Photo Booth)
Uses OBS's own Virtual Camera (decision 011). Nothing extra is installed or signed by this project.
1. First time only: in OBS, click **Start Virtual Camera**. When macOS asks, allow it in System Settings → General → Login Items & Extensions → **Camera Extensions** → OBS Virtual Camera.
2. Put the Razer Ripsaw source in the current scene, then click **Start Virtual Camera**.
3. In the other app, choose the camera **OBS Virtual Camera**. In QuickTime, use File → New Movie Recording, then the menu next to the record button.
Video only: sound stays in OBS. OBS must keep running.

## Safety
Every USB command the software can send is on a reviewed allowlist (`docs/write-allowlist.md`) and is checked before sending. Flash, EEPROM and security-chip commands are never sent. Every transfer is logged to a transcript (`captures/transcripts/`, or `~/Library/Logs/obs-ripsaw/` for OBS).

## Docs
`STATUS.md` (live state), `docs/protocol-spec.md`, `docs/test-report.md`, `docs/decisions/`, `docs/batches/`.
