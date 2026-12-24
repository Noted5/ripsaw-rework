# STATUS

_Last updated: 2026-11-22: long-session stalls (fast recovery + diagnostics installed, not yet measured), volume sliders (cause found, fix V2 waiting for approval)._

## Current phase
**Phase 3 complete: Gate G2 PASSED** (2026-11-20, through the hub): 10 minutes of continuous 1080p60 capture, 35,999 complete frames at 60.00 fps, 0 lost, 0 USB errors, max frame interval 18.8 ms; 50/50 clean stop/start cycles; correct picture at start and end. Details: `docs/test-report.md`.

Next agreed order (user, 2026-11-20): **audio** (in progress: receiver audio works; batch A sent (FPGA reg 0x07 = 0x0F), audio still empty; GL730 audio mixer found and released from reset (G1); G2 (117 writes) sent: 48 kHz 16-bit stereo audio bytes now flow, but carry only ±2 LSB noise, no HDMI tone. Cause found (`INFERRED`): the INF stores the volumes under a registry key the driver never reads, so Windows really uses 0x00. G3 (volumes to 0x00) sent: still noise only, so volume is not the cause; the receiver sends unmuted 48 kHz I2S; new lead is a TI AIC3101 codec on I²C bus 1 that our bring-up never initialises (R8 sent: no reply on bus 1; music test still noise only), `docs/batches/G-gl730-audio-mixer.md`), then **HDMI pass-through**, then the OBS plugin (Phase 4).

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

## Stability work in progress (2026-11-20)
- Built: frame ring + assembler (23 tests), continuous overlapped streaming on a dedicated I/O thread, `scripts/ripsaw-up.sh` (state-aware approved bring-up; tested in the "already up" path), `ripsawctl run SECONDS` (live statistics, sleep prevented while running).
- Measured: 10 s continuous at 249.7 MB/s, 0 USB timeouts/errors.
- Restart offset fixed with the approved FX3 flush `14` (batch R); start-up stall fixed by queueing reads before work mode; frame-ID wrap handled; buffering 32 × 64 KiB (decision 006). Gate G2 passed.

## Wanted features (user, 2026-11-20)
- **Pass-through lead (2026-11-20):** the driver holds a full HDMI transmitter driver for a chip at I²C 0x7A (ADV7511-family addresses and init values). It runs only when DevConfig byte 0x13 bit 3 is set, and our bring-up never powers it up. R9 sent: chip confirmed as **ADV7511**, powered down, and it sees the Lenovo (HPD + monitor sense). T1 sent (106/106 OK): transmitter powered up, PLL locked, black image on as predicted. After T1 the Lenovo showed solid green (black image through the YCbCr→RGB converter). T2 (unmute) sent: the Mac picture appeared with wrong colours and speckle (wrong input format: 4:4:4 instead of 4:2:2). A monitor power cycle resets the ADV7511 (needs re-init on HPD). T3 format fix sent: correct picture, no artifacts, but a red tint. Cause: the CSC red offset never latched (T1 compaction dropped its low-byte write). T4 sent: the CSC now matches the driver's table exactly. **Pass-through WORKS: correct picture and colours on the Lenovo (user, 2026-11-20).** Limits: DVI only (no audio). Monitor power cycles are handled: `rs_tx_poll` re-inits the transmitter within about 1 s (tested: picture back with correct colours). It runs inside `run` and in `txwatch`. Decision 007. `scripts/ripsaw-up.sh` now also covers audio (A, G1–G3) and pass-through (txup). The card LED stays solid red (user).
- **HDMI pass-through** (Ripsaw HDMI OUT → monitor, here a Lenovo 1080p60) is a required feature, not optional. Currently dark. Planned after stability (Gate G2) and audio. Leads: VX8897 `SetParam` tables / other modes, other enables.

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
1. Audio: trace the driver's audio set-up (FPGA reg 0x07 `SetAudioInputFormat`, receiver audio interface, TI3101 codec, side-block format) and propose it as a reviewed batch.
2. HDMI pass-through (wanted): VX8897 configuration beyond `SetAllOutputMode`, other enables.
3. Phase 4: `libripsaw` session API (bring-up, start/stop, frames, hot-plug) and the OBS source plugin.
4. Remaining quality-bar tests: direct port, 720p60/1080p30 and mode changes, HDMI replug, USB hot-unplug, sleep/wake, 100 cycles with leak checks, latency, fuzzing.

## What the user must do
- Pass-through audio (in progress): R10 done (Lenovo = HDMI sink, 2-ch LPCM 48 kHz). T5 sent (HDMI mode + audio packets; the TX measures a 48 kHz audio clock), but the headphones stay silent: both GL730 outputs carry no music. G4 diagnostic done: 0x3F = mute; the capture noise is the analog external input; **every digital GL730 input carries exact zeros**, so HDMI audio is lost between the ADV7604 output and the GL730. VX8897 ruled out (the driver only resets it and enables its outputs, as we do). R11: **the chip at 0x30 is a TI TLV320AIC3101 codec at power-on defaults** (not a VX8897). C1 sent: the codec now runs as the line-in ADC. **AUDIO WORKS (2026-11-20):** PCA9539A P0 pins 0/1 are the HDMI/component audio mux. Our bring-up had set component (0x72). M1 (P0 := 0x71) → the Mac's music is in the USB capture (16-bit stereo 48 kHz, L/R correlation 0.96). **Pass-through audio works too** (user: music in the Lenovo's headphones). Bring-up updated: `scripts/ripsaw-up.sh` now also runs C1 (codec) and M1 (HDMI audio source); `txup` and the hot-plug supervision add T5 (HDMI mode + audio) when the monitor's EDID has an HDMI block. Decision 008, spec §12. **Cold power-on tested (2026-11-20):** after a replug, `scripts/ripsaw-up.sh` brings up video, captured audio and pass-through (picture + sound) in 3.5 s, all confirmed by the user.
- To bring the card up after a replug: `scripts/ripsaw-up.sh` (video, audio mixer, pass-through, only what is missing).
- Optional, any time: play audio from a phone into the card's 3.5 mm input while I capture (no cable handy right now).
- Tell me whether the Lenovo on HDMI OUT shows anything now (G2 set the TX audio path).
- Optional: set the Mac's sound output back to your usual device.
- Decide on decision 003 (one read-only flash read, or not). No rush: it only matters at Phase 3 init.
- Later (Phase 3): move the card to a direct USB-C/USB 3 port on the Mac, without the hub. Keep the Mac's HDMI output connected.

## Next (2026-11-20)
1. Phase 4 (in progress): **libripsaw done and tested on the card** (`rs_bringup`, `rs_session`: 8 s session, 60 fps, 0 rejected/dropped, audio 48 kHz with music, clean stop; `ripsawctl session`). **OBS plugin works (2026-11-20):** `scripts/install-obs-plugin.sh` installs `obs-ripsaw.plugin`. OBS 33.0.1 shows the "Razer Ripsaw" source with picture and audio (user), streaming 0.3 s after the source is added. Downloads used: obs-studio `libobs/` 33.0.1 (4.9 MB) and SIMDe v0.8.2 headers (9.9 MB after trimming), both in `~/Code/ripsaw-build`. Latency measured: capture median 48 ms; end-to-end into OBS (60 fps) 62–84 ms, mean 76 ms (under 100 ms). README and NOTICE written. Replug soak: 15/15 USB and 16/16 HDMI replugs recovered automatically (5 + 4 more needed for the 20/20 bar). Leak check: 100/100 cycles, 0 leaks, fds/memory flat. Fuzz: 3.58 M inputs in 30 min, no crash (mutation fuzzer; libFuzzer runtime not available in Apple clang). Sleep/wake: 3/3 cycles resumed on their own, 4.2–6.2 s after full wake. Colour: the card outputs BT.709 full range (test pattern, RMS 2.8); the plugin default was corrected from limited to full and reinstalled. Replugs complete: USB 21/21, HDMI 20/20. Modes (F2): 1080p 60/50/30/24 detected and streamed; mode changes recover ~1.7 s after the switch. 720p tested with a console: detected, captured at 60 fps with a correct picture, and pass-through picture + sound on the Lenovo. **HDCP:** detection + protected-content frame done and verified. Finding: macOS HDCP-encrypts its output to the Ripsaw on every connect, so with the rule enforced the Mac desktop shows the protected frame; earlier Mac captures today were receiver-decrypted (the rule was not yet enforced). Decision for the user: accept this, or (needs explicit approval and a rule reading) stop the card from advertising HDCP to sources. 30-min OBS run with the console: pass-through perfect; capture has a few flagged mis-framed frames per minute and rare stalls (auto-recovery ~1.2 s), traced to the console dock's HDMI output (same cable is clean with the Mac; not hubs, polling, bandwidth or the PLL gear; P2 applied anyway). OBS source made unbuffered; re-measured with a 240 fps slow-mo video against the Lenovo pass-through: OBS lags the pass-through by 46–52 ms (mean ≈ 49 ms, was 76 ms buffered; excludes the Lenovo's own input lag). Known limitations in README.
2. Quality-bar tests still open (2026-11-20): the 30-minute zero-drop run is unmet with the console (dock-side frame loss, a known limitation) and can't be run with the Mac as source (HDCP). Direct USB 3 port is not available (only USB 2.0 direct, which is too slow). Done: modes, HDMI and USB replug, sleep/wake, 100 cycles with leak checks, latency (re-measured unbuffered), fuzzing.
3. Phase 5 gate (2026-11-20): **a CoreMediaIO Camera Extension can't be installed with the user's setup.** Evidence: Apple's "Supported capabilities (macOS)" table (developer.apple.com/help/account/reference/supported-capabilities-macos, read 2026-11-20) marks the **System Extension** capability for ADP and Developer ID only, not for the free "Apple Developer" membership. The only alternative is `systemextensionsctl developer on`, which needs SIP disabled, and that is ruled out. Locally: Xcode 27.2, 0 code-signing identities. `OBSERVED`. Options put to the user: (a) OBS's own Virtual Camera (signed by the OBS Project) fed by the obs-ripsaw source, giving a system-wide camera with no signing on our side; (b) join the paid Apple Developer Program; (c) stop Phase 5. **User chose (a). Done and verified:** the OBS Virtual Camera extension is approved (`[activated enabled]`), macOS lists "OBS Virtual Camera" (1080p60), and QuickTime and Photo Booth show the console picture (user). Decision 011; README section "System-wide camera". Not tested: Zoom and Safari. Optional later: a CoreAudio device for HDMI audio outside OBS.

## User observations (2026-11-20, evening)
- **Hub comparison measured (2026-11-20 23:06–23:23):** the card is back on the first hub. Missing frames were 0.53/min there vs 7.61/min on the second hub (2.66/min in the earlier first-hub run); stalls were 0.12 vs 0.29/min. The user's observation is confirmed, and the earlier "hubs ruled out" is corrected. The card stays on the first hub. Still not zero.
- **Card LED done (2026-11-20):** R12 + L2 approved and tested. Channel 1 = red, channel 2 = green, both = yellow. The OBS plugin drives the agreed scheme: red = idle, green blink = waiting, green = 1080p, yellow = 720p, red breathe = recording, red fast blink = streaming, alternating = both, red blink = HDCP. Verified by the user in OBS (all states matched; live streaming not tried). `docs/batches/L2-led.md`.
- Board photo cross-check (spec §13): the transmitter is an ADV7513 and the "GL730" is a CS42L73-family part. The user's AVerMedia GC551 driver installer was analysed as data (unpacked by parsing, never run; spec §14). It is the same code base, with the same FPGA registers and the same recovery workaround. **It has no fix for the console-dock drops.** New in it: 59.94/60 Hz detection and an HDCP-handshake option.

## Work block 2026-11-20 late evening: optimisation, settings, status screens
- **Hide stalls** (`c684344`, not yet measured on the card): the last frame is held for up to 3 s, audio gaps are filled with silence (overlap trimmed), stall detection is 250 ms (was 500), and the quick retry is 100 ms (was 300). Before: each stall was about 1.3 s of black, and OBS added 21 ms of audio buffering after some restarts.
- **Status screens** (own design, decision 012): NO SIGNAL, OUT OF RANGE (with mode), CONNECTING, PROTECTED, CARD NOT FOUND. Rendered and checked as images; tests on 5 sizes.
- **Plugin settings:** LED status, status screens, hold frame, pass-through supervision. They take effect at runtime.
- **Optimisation:** copy-free frame hand-off from the ring (saves one 4 MB memcpy per frame, about 250 MB/s at 1080p60); per-session audio buffer (was a shared static).
- **S1 card picture adjustment done:** approved, implemented and verified. The OBS sliders change the capture **and the HDMI OUT pass-through** (user; corrected, my first reading was wrong). `docs/batches/S1-picture-adjust.md`.
- Tests: test_core 681, test_capture 40, test_parser 21, all pass.
- Plugin installed (23:46). **NO SIGNAL screen verified** (user: it appears with the console off). **Still to do (user):** the 15-minute console stall test (stall counts, audio buffering).

## Waiting for the user (2026-11-21)
- **Volume sliders (V1):** register round trip verified on the card. The test by ear with the console on is still to do: the capture slider should move only the OBS meter, the pass-through slider only the headphones. OBS's log should then show "volume: capture …" lines.
- **15-minute console stall test** with the stall-hiding plugin: stall count, recovery time, and whether OBS still adds audio buffering after restarts.
- **X1 Aux test** (approved, implemented, not yet run): OBS closed, console on a silent screen, phone playing into the Aux jack, then `scripts/x1-aux-test.sh`. If the level jumps with LINE2 on, propose an Aux level slider.
- Done since: input info line and 59.94 detection (59.94 not yet seen with a live signal). Mic mixing on the card ruled out (`docs/batches/M2-mic-input-study.md`).
- **720p downscale on the card: not possible** (static study D1, `docs/batches/D1-scaler-study.md`, nothing sent). FPGA reg 0x22 only halves the frame rate (60→30); the frame size is unchanged. The real resolution converter (VX8897) isn't on this board. OBS's own scaling stays the way to get 720p. No batch proposed.
- Remaining feature candidate: a Mac audio device for HDMI audio outside OBS (needs sudo to install a HAL plug-in; only if you want it).

## Work block 2026-11-22: long-session drops, volume sliders
- **User report:** the volume sliders don't work at all. After about 30 minutes of play the drops make it unplayable.
- **Drops, from the logs** (`2026-11-21 22-59-22.txt`, about 2 hours, played from the OBS preview, nothing on HDMI OUT):
  - Stalls rose with play time: 3, then 11, then 18 per 10 minutes.
  - USB was clean: every transfer a full 64 KiB, 0 timeouts. The receiver stayed locked.
  - 2,941 complete units were rejected for their size. Each stall froze the picture for about 850 ms.
- **Done (decision 013, not yet measured on the card):**
  - A run of 3 rejected units counts as a stall at once.
  - Stalls restart in place: same approved packets, no USB reopen, no 100 ms pause.
  - The stop is noticed after 20 ms instead of 100 ms.
  - Rejected-unit sizes are logged by class (16 KiB blocks vs whole lines), and so is the freeze length ("picture back N ms").
  - Tests: test_capture 51, test_core 833, test_parser 21, all pass. Plugin installed.
- **Volume sliders:** V1 set the analog 3.5 mm ("external") input, not HDMI. My error: it relied on G4, which ran before M1. Fixed as **V2** (`docs/batches/V2-hdmi-volume.md`): 0x47/0x48 and 0x4F/0x50. **Approved and installed 2026-11-22; register round trip verified on the card.** The old V1 registers are now the "Aux / 3.5 mm" sliders. Still to check by ear. The M2 and X1 premises are withdrawn; Aux may already be mixed with the console.
- **59.94:** not verified. The info line said 60p.
- **What the user must do:**
  1. With the console on, move "Console volume: capture" (only the OBS meter should change) and "Console volume: HDMI OUT" (only the Lenovo's headphones).
  2. Play a long session again with the new plugin, then quit OBS. I'll read "rejected units … last sizes", "quick restart" and "picture back" from the log.
  3. Optional: say whether the card feels hot after an hour (heat is a guess for the rise over time).

## To-do list (2026-11-22, after the code review)
Code review findings, most important first. 1-4 fixed 2026-11-22 (decision 014, tests pass under ASan/UBSan and TSan, plugin installed; not yet tried in a real OBS session):
1. **DONE** Restart on steady stutter: also restart when more than N units in one second are rejected (today only 3 in a row or 250 ms without frames).
2. **DONE** Rotate and clean up the USB transcripts (one OBS session wrote 119 MB; the log folder holds 207 MB). Keep logging every transfer.
3. **DONE** Clear `protected_flag` at the start of every attempt (HDCP + unplug or stop can leave picture and audio switched off).
4. **DONE** Session tests: `stream_run` in the replay transport, tests for stalls, quick restarts and HDCP; add a ThreadSanitizer build.
5. **DONE** (approved 2026-11-22) Command replies: after an IN timeout, drain EP 0x81 before the next command (never observed: 0 timeouts in all OBS transcripts). Confirm with the user first.
6. **DONE** Picture comes back 2 s after HDCP ends; should be about 0.1 s.
7. **DONE** Monitor hot-plug re-init runs on the frame loop (picture freezes up to about 1 s).
8. **DONE** Check the `pthread_create` result in `stream_once`.
9. **DONE** Atomics for counters and settings shared between threads.
10. **DONE** libusb event loop: stop after persistent errors; limit error resubmits.
11. **DONE** `static rs_batch` in `run_attempt` and `tx.c` (one session per process today).
12. **DONE** 59.94 reference counts are only 2 lines apart (label only).
13. **DONE** Info line "restarts" leaves out quick restarts.
14. **DONE** Remove the X1 allowlist rule (X1 dropped).
15. **DONE** `ripsawctl volume` accepts non-numbers as 0 (mute).

New feature requests (user, 2026-11-22):
16. **LED off when OBS isn't running (toggle).** With the setting on, the plugin sets the existing approved "off" preset when OBS quits, instead of steady red. No new USB packets. When the card is plugged in while OBS is closed, the card starts steady red (power-on default, `OBSERVED`), and nothing on the Mac talks to it. Covering that needs a small background helper (a per-user LaunchAgent, no sudo). It would wait for 1532:0D00, set "off", release the card and stay out of OBS's way. Note: an unpowered or replugged card always starts red again until something writes to it.
17. **LED brightness slider.** FPGA reg 0x81 looks like the LED level in percent: the presets use 0x00, 0x1E (30), 0x46 (70), 0x64 (100) (`INFERRED`). The allowlist (L2) only allows those exact values. A slider needs a new rule: reg 0x81 := 0x00..0x64, plus the matching preset writes. Needs a short study of the driver first, then a batch for approval. Not implemented until approved.

### Work block 2026-11-22 (review fixes 1-4)
- **Proven (tests, no hardware):** the simulated-card session tests (40 checks) cover these cases:
  - steady stutter now restarts ("N rejected units in the last second");
  - a 3-unit bad burst restarts in place even when good units follow at once;
  - HDCP shows the protected frame with no card audio, then resumes;
  - HDCP plus unplug no longer leaves the picture off (this test failed before the fix);
  - the transcript rotates while streaming, keeping at most 4 parts.
- **Test results:** test_core 859, test_capture 62, test_parser 21, test_session 40 checks, 0 failures, in both the ASan/UBSan and the TSan builds.
- **Not proven:** whether a restart actually clears the card's intermittent bad units in a real session (`INFERRED`).
- **User:** play a long session with the new plugin, then quit OBS. The log lines to look for are "rejected units in the last second", "quick restart" and "picture back N ms".

### Work block 2026-11-22 (review fixes 6-15, decision 015)
- **Fixes:**
  - HDCP end resumes after about 0.6 s instead of 2 s (test: under 1.2 s with the real 2 s retry pause).
  - The monitor re-init on HDMI OUT runs in small steps (test: no frame gap over 150 ms; same packets as before, replay test).
  - Stream-thread start is checked.
  - Atomics for flags, settings and counters (TSan clean, including slider moves while streaming).
  - No shared static batches.
  - libusb error limits (not testable without the card).
  - The raw 59.94 measurement is logged at each start.
  - The info line counts quick restarts.
  - X1 rule, command and script removed.
  - `ripsawctl volume/cpadjust` reject non-numbers.
- **Test results:** test_core 881, test_capture 62, test_parser 21, test_session 50 checks, 0 failures, in both the ASan/UBSan and the TSan builds.
- **Plugin NOT installed yet:** OBS was running. User: quit OBS, then run `scripts/install-obs-plugin.sh`.
- **Open:** items 16-17 (LED features).
- **Item 5 done (approved):** after a timed-out read, the next read empties EP 0x81 first (IN only, nothing new sent). Replay test: a late reply is discarded and the next read gets its own value (it failed before the fix). test_core is now 885 checks.

### Work block 2026-11-22 (LED features, items 16-17)
- **16a done:** new OBS setting "Turn the card LED off when OBS closes (instead of steady red)", off by default. It uses the approved L2 "off" preset. Session test: on quit the LED registers hold "off" with the option and "c1" (red) without it, 0 refused.
- **16b built, not installed:** `ripsaw-led-agent` (`src/tools/ripsaw-led-agent.c`).
  - It checks for the card every 2 s. When the card appears, it waits 3 s so OBS can claim it first, then sends P1 plus the L2 init and "off" preset. If another program has the card, it leaves the LED alone.
  - Tried once on the card (`--once`, `captures/transcripts/2026-11-22-194833-led-agent-once.txt`, sha256 a49573…5220): 6 packets OK, 0 refused. Whether the LED actually went dark is not confirmed by the user yet.
  - Install: `scripts/install-led-agent.sh` (per-user LaunchAgent, no sudo). Undo: `scripts/uninstall-led-agent.sh`. Not run: it is a persistent login item, so it needs the user's OK.
- **17 proposal:** `docs/batches/L3-led-brightness.md`. The driver only ever writes 0/30/70/100 to reg 0x81. Step 1 tests dimming with already-allowed packets; step 2 adds rule L3 (0x81/0x82 := 0..100). Waiting for approval.
- **User:**
  - Is the card's LED dark right now (after the `--once` test)?
  - Should I install the LED helper?
  - Do you approve the L3 step 1 test (green at 30 % and 70 %)?

### Work block 2026-11-22 (LED helper installed, L3 step 1 run)
- **LED helper installed** (approved): the LaunchAgent `local.ripsaw.led-agent` is running and logged in `docs/system-changes.md`. At 19:53:19 it found the card and sent "off". The next read-back showed the "off" registers (`F1 00 … 11`). `OBSERVED` (registers); the user hasn't confirmed by eye yet.
- **L3 step 1 run:** green 100/30/100/70/100/30 %, 31 packets OK, 0 refused. The LED is left at green 30 %.
- **User:** did the LED get visibly dimmer at 30 % and 70 %? Is it dim green now? If yes, step 2 (rule L3 plus the OBS slider) needs approval.
- **L3 step 1 result (user):** "Yes, it dimmed". 0x81 = LED brightness, `OBSERVED`. Step 2 waits for approval.

### Work block 2026-11-22 (L3 brightness slider, approved)
- **Done:**
  - rule L3 plus the OBS slider "Card LED brightness" (0–100 %, default 100), and `ripsawctl led PRESET --brightness N --send`;
  - tests: test_core 1408, test_session 65 checks, 0 failures, in both the ASan/UBSan and the TSan builds;
  - plugin installed;
  - on the card: green at 10 % sent, 0 refused.
- **User:**
  - Is the LED dim green now?
  - Next time in OBS, try the slider.

### Work block 2026-11-23: long play session result (log read)
- **Log:** OBS `2026-11-22 22-33-17.txt` (sha256 c1c605e3…53d5), 22:33 to 00:15, about 1 h 42 min, 1080p60. Everything below is `OBSERVED` from that log.
- **Better than the 2026-11-21 session:**
  - 22 stalls, against 3/11/18 per 10 min before. Now 1 to 5 per 10 min, and they did **not** rise with play time: 22:30–23:30 had 3/4/5/3/2/3, 23:30–00:10 had 1, 0, 0, 0, then 1.
  - Freeze per stall: 595–660 ms (median 626), against about 850 ms before.
  - Every stall was a quick restart (the receiver stayed locked). There were no full reopens in play. USB showed 0 timeouts and 0 errors, with 0 ring drops.
  - 298 rejected units out of 358,552 (0.08 %).
- **The stutter restart never fired.** The reject rate never reached 10 in one second. Rejects come one at a time, mostly short "lines" units. Stalls track the reject rate: both were high from 23:00 to 23:20 (67 and 54 rejects) and almost gone from 23:30 to 00:05 (2–6). So the cause looks tied to what the console was sending, not to heat or time. `INFERRED`
- **00:05:01:** the input went away (`0x4095p 0 fps`). The picture came back at 00:05:48, 47 s later, after a normal retry. This was probably the console (standby, a resolution switch or an app change), not the card. `INFERRED`, ask the user.
- **Start-up:** 14 "receiver not locked" retries over 29 s while the console was waking up. Normal.
- **Ideas, not done:** shorten the freeze (the 250 ms no-frame threshold plus about 350 ms restart), for example by restarting after fewer ms once a lone reject is followed by silence. This needs a decision and no new USB traffic.
- **User:**
  - What happened at about 00:05 (console standby, a game switch)?
  - What were you playing 23:30–00:05, when almost nothing dropped, compared with 23:00–23:20?
  - Was it playable this time?

### Work block 2026-11-23: shorter freeze per stall (decision 016)
- **User:** "playable, but still noticeable".
- **Done:**
  - the stall threshold went from 250 to 150 ms (at least 5 frame times at low frame rates);
  - the I/O thread now starts during the driver's second 100 ms wait, and our extra 50 ms wait is gone. Same packets, same order. The card's idle → work gap goes back to the driver's 100 ms, and a test checks it is never shorter;
  - new stats `gaps_100ms` and `gap_max_ms`: pauses that ended on their own.
- **Tests:** test_session has 82 checks (pause tests added), test_core 1408, test_capture 62, test_parser 21, with 0 failures in the ASan/UBSan and TSan builds. The simulated freeze is 357 ms. Plugin installed (arm64).
- **Expected on the card:** about 455 ms per freeze instead of about 620. `INFERRED`, not measured yet.
- **User:** play again, then quit OBS. I'll read "picture back", "gaps_100ms" and "gap_max_ms".
- **Card temperature (user, 2026-11-23):** after about 1 h 42 min of play the case was "a bit hot, but bearable". `OBSERVED` by the user, not measured. In that session stalls did not rise with play time: most came in the first hour and almost none after 23:30. So heat probably isn't the main cause of the stalls. `INFERRED`

### Work block 2026-11-24: "it broke while I was playing" (log read, OBS still running)
- **Log:** OBS `2026-11-24 18-21-44.txt` (sha256 aa463e65…5fcddb2f) and transcript `transcript-2026-11-24-182147.txt`.
- **18:29:06, the card reset itself.** `OBSERVED`
  - A bulk transfer failed, then an HDCP read failed with LIBUSB_ERROR_IO, then the device was gone (NO_DEVICE).
  - It came back at 18:29:13 in the **power-on state** (PCA out0=0x31 cfg1=0x89, "video: power-on state"). The plugin ran the full bring-up and was streaming again at 18:29:17. So the picture was gone for about 11 s.
  - The last packets before it were reads only (R1/R2 HDCP polls, R9 pass-through reads). There was no write since the quick restart at 18:29:01, 5 s earlier.
  - A reset to power-on that happens without any command points to power or the connection, not to a command. `INFERRED`
- **Connection:** the card is behind a USB 3.1 hub (a dock), together with an AX88179A Ethernet adapter and another 4-port hub. It is allocated 2 W (400 mA). The user said it gets "a bit hot". A bus-power dip through the dock is the most likely cause. `INFERRED`
- **Freezes:**
  - Shorter, as planned: 23 freezes, median **466 ms** (297–507), against 626 before. `OBSERVED`
  - But **more often:** 23 in 24 min, against 22 in 102 min. Rejected units also rose, to about 7 per minute against about 3 before. Rejects don't depend on the stall threshold, so the card itself sent more damaged frames this session.
  - Self-ended pauses: gaps_100ms 2, gap_max_ms 119. So pauses that heal between 100 and 150 ms are rare, and the 150 ms threshold isn't causing extra restarts. `OBSERVED`
- **LED helper at 18:29:27:** it saw the card reappear, tried to open it, got ACCESS (OBS had it), and left it alone. Working as designed.
- **User:** what did "broke" look like (the 11 s black-out, or something still wrong)? Try the card in a port on the Mac itself, not the dock/hub.
- **Follow-up (18:50), user: "still broken now" (freezes, black/frozen, sound):**
  - OBS was still receiving 60 fps. I looked at the preview (computer use, OBS read only). The Switch home menu showed at normal brightness. The dark frame seen before it was the game's own dimmed scene, not a fault.
  - **Damaged frames are rising steeply:** 2–9 per minute in the first 20 min, then 12/19/16/19/21, then **40 per minute at 18:50**. Freezes come every 30–70 s. The card is getting worse as it runs, which fits heat or power. `INFERRED`
  - **Sound:** at 18:44:53 OBS added 128 ms of audio buffering for the Ripsaw source (total 149 ms) after a restart. OBS never removes it until it restarts, so the sound stays about 0.15 s late. `OBSERVED`. A possible code follow-up: keep the audio timestamps steady across a restart so OBS doesn't add buffering.
  - **Advised:** quit OBS, unplug the card and let it cool for 5–10 min, then plug it straight into the Mac, not the dock, and restart OBS.

### Work block 2026-11-24 (evening): deeper USB queue (decision 017)
- **After the cold replug (still on the hub; the user has no USB-C to USB-A 3 adapter):** 13 and then 23 rejected units per minute from the start. So it isn't only heat. `OBSERVED`
- The internet runs over the dock's Ethernet (en10, about 150 KB/s while I measured) on the same hub as the card.
- **Done:** 64 stream transfers in flight instead of 32 (16 ms of slack instead of 8; 64 was tested safe in decision 006). Tests pass. **Installed 2026-11-24** (OBS closed). Check in the next transcript: "stream start: ..., 64 in flight".

### Work block 2026-11-24 (night): long session with 64 transfers in flight, audio delay fix
- **Log:** OBS `2026-11-24 19-11-38.txt` (sha256 d887db4e…072e238c). OBS ran 19:11–23:39 with about 3 h 35 min of picture; the console was off or in standby 20:54–21:42 and after 23:36. Every stream started with "64 in flight". `OBSERVED`
- **Much better on the same hub:**
  - rejected units: 0–11 per 10 min (one 26), 89 in total. Earlier the same day it was 13–40 **per minute**;
  - 14 stalls in about 3.6 h (12 no-frame, 2 three-in-a-row), against 23 in 24 min earlier that day;
  - freezes: median 470 ms (451–523);
  - no USB errors, no card resets.
  The deeper queue (decision 017) fits this result. The card had also cooled, so heat or power can't be fully ruled out as a contributor. `INFERRED`
- **22:12:30:** a three-in-a-row stall could not restart quickly because the receiver was not locked, so the picture was back only after 45 s. It looks like the console signal dropped. Ask the user.
- **Audio delay found and fixed (decision 018):** OBS buffering grew 21 → 149 → 298 → 960 ms (max) because of two plugin timing bugs: the silence fill never stopped, and late audio was stamped in the past. The fix is the new `src/core/aclock.c` with `tests/test_aclock.c`. All tests pass in both builds. **Installed 2026-11-24** (OBS closed). Next session: OBS should log no "adding … audio buffering" for the Ripsaw after the start, and the new counter `audio_late_skips` should appear in the stats line.

### Work block 2026-11-25: user checks, LED-off-on-quit fix
- **User confirmed by ear/eye (2026-11-24/25):**
  - Aux / 3.5 mm input: sound reaches OBS;
  - "Console volume" sliders: working;
  - LED brightness slider in OBS: working.
- **User:** "turn the LED off when OBS closes" worked before but not any more.
  - **Cause (`OBSERVED`):** at the 23:44:56 quit, OBS was between retries (console off, receiver not locked). The card was closed during the 2 s pause, so the stop sent nothing. The last LED writes, at 23:44:54, were the waiting pattern. The earlier quits at 18:51 and 19:08 happened with the card open, and those sent "off" (`81=00`).
  - **Fix:** if a stop comes while the card is closed, the session opens it once more and sends the stop preset. That is P1 (version guard 0x64) plus L2, the same packets as before; no new rules. New session test: no signal, stop in the pause, LED ends "off" with exactly one extra open. It fails without the fix.
  - **Tests:** test_session 88, test_aclock 14,877, test_core 1408, test_capture 62, test_parser 21, with 0 failures in the ASan/UBSan and TSan builds. **Installed 2026-11-25.**

### Work block 2026-11-25: new status screens (decision 019)
- **Design** chosen by the user over several mockup rounds (`docs/design/status-screens-mockup.html`):
  - open layout with a large icon tile and a soft status-colour glow;
  - system font and smoothed corners;
  - 32 rounded shapes drifting at 60 fps;
  - sentence-case copy.
- **Built:** `plugins/obs-ripsaw/src/screen-render.c` (CoreGraphics/CoreText) and a 60 fps render thread in the plugin. Protected content now uses the native screen too.
- **Checked:**
  - `render-screens`: 26 checks, 0 failures, 1.2 ms per frame;
  - core tests unchanged and passing;
  - installed, and OBS showed the new "No signal" screen with moving shapes (console off), at 60/60 fps, OBS CPU meter 2.4 %.
- **Not seen yet:** the other screens live (starting, unsupported mode, protected, card not found).
- **User (2026-11-25):** "now everything works": the new screens are confirmed in OBS.

### Work block 2026-11-25: installer package (decision 020)
- **Built:** `scripts/make-installer.sh` produces "Ripsaw for OBS" (`Install.command`, `Uninstall.command`, `Read me.txt`, `payload/`). The zip is on the Desktop. The plugin, LED helper and `ripsawctl` are self-contained, with libusb linked in, arm64, macOS 26 or later.
- **Tested** in a throwaway home folder (install, reinstall without the helper, uninstall). **Not tested** on a real second Mac.

### Work block 2026-11-25: our own EDID "Ripsaw rework" (decision 021), frame-rate note
- **Agreed list (user, 2026-11-25):**
  1. Own EDID: spec, generator with tests, pinned in the allowlist (approved by the user).
  2. An "EDID" choice in Properties.
  3. User tests.
  4. Make it the default.
  5. Frame-rate mismatch note.
  6. Later: lag measurement (read-only), CEC check (read-only, needs a new read entry), interlaced support.
  7. Not doing: HDR, VRR, ALLM, deep colour, anything above 1080p60.
- **Built:**
  - `src/core/edid.c`: "Ripsaw rework", maker RSW (not in the UEFI PNP registry), SHA-256 `f6237bfc…a0e2`. Spec §3.1.
    - Video: progressive only, up to 1080p60.
    - Colour range selectable (VCDB QS/QY) and the "Game" content type; no deep colour or HDR.
    - The physical address stays at 0x9F, so batch E is unchanged apart from the EDID bytes.
  - The session accepts either pinned image, logs which EDID the card holds (R4 reads), and applies a new choice at the next replug.
  - `ripsawctl up|session|edid … rework` uses ours.
  - Plugin: "EDID (what the console sees)" choice (default Razer original; ours if the Razer file is missing), with a note showing what is on the card. A warning in Properties and the log when OBS's frame rate doesn't match the input (`rs_rate_mismatch`), e.g. 60 vs 59.94 = a repeated frame every 16.7 s.
- **Tests:** 0 failures in the debug (sanitizer) build:

  | Test | Checks |
  |---|---|
  | test_edid | 54 (new) |
  | test_session | 103 (also passes without the Razer file) |
  | test_core | 1418 |
  | test_capture | 62 |
  | test_parser | 21 |
  | test_aclock | 14,877 |

  The plugin builds.
- **Not done:**
  - installed 2026-11-25 (OBS closed): signature OK, arm64, new EDID code and text present;
  - not tried on the card.
- **User to do:**
  1. Quit OBS so it can be installed.
  2. Then in Properties pick "Ripsaw rework", unplug and replug the card's USB.
  3. Check: macOS display name "Ripsaw rework"; console picks 1080p60; console colour range setting changes the picture correctly; 720p30 if the console offers it.

### Work block 2026-11-25: "Ripsaw rework" tested, now the default; installer without Razer data
- **On the card (OBS log 14:23):**
  - The EDID choice was switched at 14:23:33, and the card was replugged at 14:24:00.
  - Then "bring-up: edid OK" and "EDID on the card: Ripsaw rework".
  - The console streamed 1080p60, then 720p60 (14:25:33), then 1080p60 again.
  - **User:** "everything's good", which covers the display name and the colour range. `OBSERVED`.
  - 720p30 was not seen in the log, so it is still untested.
- **Fixed:** while waiting for a replug, the "applies after the card is replugged" line repeated on every retry (every 2 s). It is now logged once per change, with a test.
- **Default** is now "Ripsaw rework" (the `edid` setting is 1).
- **Installer:**
  - `make-installer.sh` no longer adds the Razer EDID file.
  - It fails if any `.bin` file is in the package, or if the Razer EDID bytes are found in any file. A planted copy was caught.
  - "Read me" no longer says the package can't be shared.
  - `install-obs-plugin.sh` adds the Razer file only if it exists, so "Razer original" stays selectable on this Mac.
- **Tests:** test_session 104, passing with and without the Razer file and in the TSan build; all other tests pass.

### Work block 2026-11-25: CEC check, step 1 (proposal C)
- **Read (R1 only):** IO 0xF4 = 0x80, so the ADV7604's CEC map is at 0x80. IO 0x4D, 0x4E and 0x50 are 0x00: no CEC interrupts are enabled. The Razer driver has no CEC code.
- **Proposal:** `docs/batches/C-cec-listen.md`.
  - **C1:** new read rule R13, CEC map 0x00–0x2F.
  - **C2:** listen only. Power up the CEC block, enable receive, poll for up to 120 s while the user turns the console off and on, then power down. No logical address and no transmit, so the card stays invisible on the bus.
  - **Waiting for:** user approval, and the console's HDMI-CEC setting turned on.
- **CEC, later the same day:**
  - **C1 (reads):** the map answers.
  - **C2 (listen 300 s, console power-cycled with CEC on):** 0 frames.
  - **C3 (two polls, to 4 and to 8):** the chip showed no completion and no counters, so the result is inconclusive.
  - Every run: guards passed, only approved writes, block powered back down.
  - **Recommendation:** stop CEC, since the benefit is small and the next step would need IO-map interrupt writes. Details in `docs/batches/C-cec-listen.md`.
- **CEC, final (C4):**
  - With the CEC interrupt mask on, two polls latched no status at all (no acknowledge, no no-acknowledge, no line fault), and a 120 s listen got 0 frames.
  - The state was restored, and only approved writes were sent.
  - **Conclusion (`INFERRED`):** the CEC engine doesn't run on this board, most likely because the pin or the clock is not wired.
  - **CEC is dropped.** Next on the list: the read-only lag measurement.

### Work block 2026-11-25: lag measurement (read-only)
- **Built:**
  - `t_start_ns` (first-byte time) in the assembler, with a test;
  - `ripsawctl lagtrace [--all]`;
  - `tools/latency/vsync-counter.swift` (counter with Apple presented times);
  - `tools/latency/lag-join.py`.
- **Mac as the source:** blocked by HDCP (macOS encrypts its output to the card), so not pursued. The Mac now names the display "Ripsaw rework".
- **Console run:** each 1080p60 frame arrives over 16.2 ms (median), and the next starts 0.07 ms later. So the card streams at line pace and doesn't burst a stored frame.
- **With the earlier 31 ms minimum:** the card adds at most about 15 ms. So the card doesn't hold a frame, and there is no card-side lag to remove (`INFERRED`). Details in `docs/batches/LAT-lag-measurement.md`.
- **Left from the list:** interlaced support.
- **Interlaced: parked.**
  - The plan is in `docs/batches/F3-interlaced.md`. From the driver: FPGA FR codes 1 = 60i and 4 = 50i, and an interlaced source arrives as one unit per field.
  - The user has no source that outputs 1080i (the Switch and the Mac can't), so nothing was built or sent.
  - The interlaced flag of the plugin's EDID stays off.
- **The 2026-11-25 list is complete:**
  - done: EDID, colour range, frame-rate note;
  - answered: lag (no card-side lag) and CEC (not usable);
  - parked: interlaced.
- **Installed 2026-11-25 15:23 (OBS closed):**
  - Plugin rebuilt and installed with the latest code. Signature OK; contains `rs_ring_commit_span`.
  - LED helper reinstalled. The one from 22 Nov predated the L3 change; it is reloaded and its log says "card plugged in: LED turned off".
  - Installer rebuilt: `Ripsaw-for-OBS-2026-11-25-e1955af.zip` on the Desktop; the older zip was removed.

### Work block 2026-11-29: play sessions of 25–27 Nov (logs read)
- **All sessions:** "EDID on the card: Ripsaw rework", 1080p60 only, no frame-rate warnings. `OBSERVED`

  | Session | Played | Stalls | Picture back after a stall | Other |
  |---|---|---|---|---|
  | **A** 25 Nov 17:28–22:37 | 4.2 h | 130 (31 per hour) | median 464 ms, p90 495 ms | 11 full restarts. Stalls built up: 1–6 per 10 min until 21:20, **82 between 21:20 and 21:40**, then fewer. In that window the card dropped off USB twice ("no device", 21:30:31 and 21:31:23). OBS added Ripsaw audio buffering twice: +21 ms at 19:00:53 (signal lost plus a USB timeout) and **+64 ms at 21:25:17** (three stalls in 6 s), for 106 ms in total. |
  | **B** 26 Nov 19:00–20:29 | 1.5 h | 28 (19 per hour) | median 474 ms | 1 drop off USB at 19:56:13. No Ripsaw audio buffering. |
  | **C** 26 Nov 21:46–23:25 | 1.6 h | **0** | – | **3 rejected units.** The stream ended at 23:25:39 (timeout, signal gone). OBS then stayed open for about 18.5 h with no signal. |

- **Problems found:**
  1. **Waiting with no signal is noisy.**
     - The session reopens the card about every 2.3 s and logs 7 lines each time: 28,543 attempts in session C.
     - That made a 14.6 MB OBS log and about 100 MB of USB transcripts. The log folder is now 592 MB.
     - Fix: wait quietly (log once per change, plus a summary every 10 min).
  2. **Audio buffering can still grow during a burst of stalls.** It reached 64 ms in one burst. The aclock rules don't cover stalls packed this close.
- **Questions for the user:**
  - What was different in session C (no stalls)?
  - Did anyone touch the cable or the hub at 21:30 on 25 Nov?
- **Both fixed (decision 022), installed 2026-11-29:**
  1. **Audio corrections:** they are now either back to back or a jump of at least 75 ms. OBS ignores smaller ones (`TS_SMOOTHING_THRESHOLD`, 70 ms), which is how it fell behind and added buffering. Reproduced in the tests first: OBS was up to 109 ms behind; now 40 ms at most.
  2. **Quiet waiting** after 3 identical failures: one line, a 10-minute summary, a 5 s pace after 5 min.
  - Tests: aclock 54,403, session 114, core 1,448, capture 64, parser 21, edid 54, with 0 failures in the debug and TSan builds.
  - **To check in the next play session:** no "audio buffering (source: Razer Ripsaw)" lines in the OBS log.
- **User (2026-11-29):** "nothing was different" in the clean session C.
  - **Logs:** the same input in all three sessions (1920 × 1080, CP measurement 3385, exact 60 Hz, HDMI). Each session's first minutes are clean (0–4 rejected units in 3 min).
  - Session C had no replug since B (the card was "already up"), but A and B also had long clean stretches.
  - **Reading (`INFERRED`):** the freezes come and go with the damaged frames the card flags, and those come from the console dock's HDMI output. That is the 2026-11-20 finding: the same cable from the Mac gave 0 broken frames in 10 min.
  - Session A built up over the evening and ended with the card dropping off USB at 21:30, which may add heat or power at the hub. No log reading tells session C apart.

### Work block 2026-12-11: sessions 29 Nov – 8 Dec read; audio follow-up
- **Freezes are much rarer.** On average a picture comes back after 0.47 s, as before.

  | Session | Played | Freezes |
  |---|---|---|
  | 29 Nov | 1.85 h | 0 |
  | 30 Nov | 1.5 h | 3 (2.0/h) |
  | 3–6 Dec | 5.6 h | 18 (3.2/h) |
  | 7–8 Dec | 1.2 h | 2 (1.7/h) |

  Before, it was 19–31 per hour. No USB drops ("no device") at all. The cause is unknown; nothing in our code that affects freezes changed in between.
- **Quiet waiting works:** "retrying quietly" plus a 10-minute summary. For example, one wait of 13,920 attempts produced a handful of lines instead of about 97,000.
- **Audio:** no Ripsaw buffering during play. Two side effects were found and fixed (decision 022, follow-up):
  - Ripsaw buffering at stream start (+42 ms on 3 Dec), caused by the first audio being placed 40 ms in the past;
  - about 50–100 ms of sound lost per damaged frame.
  - Installed 2026-12-11. All tests pass (aclock 54,704, session 114, core 1,448, others unchanged), debug and TSan.
- **To check next time:**
  - no "audio buffering (source: Razer Ripsaw)" line at all, including at start;
  - no audible gaps at damaged frames.
- **Housekeeping:** the log folder is 592 MB. USB transcripts are kept for 14 days; long no-signal waits still write about 2.6 MB per hour of transcript (every transfer is logged, as required).

### Work block 2026-12-13: GitHub (private) for working on other computers
- **Private repository:** https://github.com/Noted5/ripsaw-rework (remote `origin`, branch `main`).
  - The first push was 53c49f5: 554 files and folders.
  - 0 Razer driver files, EDID files, `.sys`/`.exe`/`.ax`/`.bin` or PDFs. Checked in GitHub's file tree.
- **Added:** `scripts/setup-mac.sh` (a fresh Mac in one command), `docs/other-computers.md` (Mac + Windows + daily pull/push), `.gitattributes` (LF endings).
- **Windows:** edit, plan and review only, until the core is made portable (first step of the Windows/Linux port).
- **Keep it private:** older transcripts contain the Razer EDID bytes and the card's serial number.
- **Not tested:** `setup-mac.sh` on a fresh Mac (syntax checked only).

### Work block 2026-12-24: Windows port started (decision 023, plan in `docs/windows-port.md`)
- **Proven:**
  - The core, tools and tests compile and link for Windows x64 with warnings as errors.
  - The same tests pass on Linux: 6/6 suites, with ASan/UBSan and with TSan.
  - On the user's PC the card runs at USB 3 speed without a hub, and no driver is bound to it (read-only checks; nothing was sent to the card).
- **Not proven:**
  - Nothing has run on Windows yet (Wine doesn't start in the cloud container).
  - The Mac build hasn't been rebuilt since the platform code moved to `src/core/platform.c`.
  - Whether WinUSB sustains 1080p60 on this PC.
- **Next:** WinUSB driver (needs approval), run the tests on the PC, first capture, then the OBS plugin.
- **User:** approve and do the driver step. Later, on the Mac: `git pull`, `scripts/setup-mac.sh` (builds and runs the tests) before installing anything from this branch.

### Work block 2026-12-24 (2): first capture on Windows, OBS plugin compiles
- **Proven (on the user's PC):**
  - The card has the WinUSB driver (set by the user), and libusb opens it.
  - Capture works: 5 minutes of 1080p60, 18,111 frames, 1 rejected, 0 USB errors, with sound. Details: `docs/windows-port.md`.
  - All 6 test suites pass there. The session test failed first: MinGW's `nanosleep` is only accurate to about 15 ms, so the simulated card ran too slowly. It now uses a high-resolution timer.
  - The status screens draw correctly there, text included (decision 024): 26 checks, 1.05 ms per frame.
- **Built, not run on Windows yet:**
  - The OBS plugin (`obs-ripsaw.dll`). The PC's newer compiler (GCC 16) refused it twice: OBS's threading header, then a path buffer 3 bytes too small. Both are fixed. A trial build there showed no other warnings, and the installed OBS 33.0.3 exports all 36 functions the plugin uses.
  - `scripts/setup-windows.ps1` and `scripts/install-obs-plugin.ps1`.
- **Not tested on Windows:** pass-through, replugging, long runs, other modes.
- **Mac:** still not rebuilt since the platform change. This block also changed the plugin's build file and its atomics.
- **Next:** build and test this on the PC, load the plugin in OBS, then the LED helper and an installer.
- **User:** approve bringing the new commit onto the PC. Later, on the Mac: `scripts/setup-mac.sh` before installing anything from this branch.

### Work block 2026-12-24 (3): the plugin works in OBS on Windows
- **Proven (user, and OBS's log):** `obs-ripsaw.dll` loads in OBS 33.0.3 and shows picture and sound. 3 minutes with 0 rejected frames and 0 USB errors, and one automatic recovery in 334 ms. Details: `docs/windows-port.md`.
- **Fixed:** the "No signal" background showed checkered dots (user). Cause: a regular dither per gradient layer. New drawing, installed on the PC and measured there: no repeating pattern left (decision 024). The new check in `render-screens` first measured a spot with text and failed on the PC by mistake; corrected, not rerun there yet. The user confirmed the new background in OBS.
- **Not tested on Windows:** the picture coming back after "No signal", pass-through, replugging the card, long runs, other modes.
- **Mac:** still not rebuilt. The new grid check in `render-screens` also runs there and hasn't been tried against CoreGraphics' drawing.
- **Next:** LED helper at sign-in, then an installer.
- **User:** look at the "No signal" screen again after the update.

### Work block 2026-12-24 (4): LED helper and installer for Windows built (decision 025)
- **Proven (user, and OBS's log):** the "No signal" screen looks smooth and the picture comes back afterwards. After the card left USB, the plugin also found it again by itself, twice.
- **Built, not run on Windows yet:** `ripsaw-led-agent.exe` (no window, starts at sign-in, stops cleanly), `ripsaw-driver.exe` (sets up WinUSB without Device Manager), the installer (`installer/windows/ripsaw.nsi`, `scripts/make-installer.ps1`).
- **Not tested on Windows:** pass-through, long runs, other modes, the driver tool's installation (needs another PC).
- **Mac:** still not rebuilt. `ripsaw-led-agent.c` changed too (the new parts are Windows-only).
- **Checked on the PC afterwards:** the installer builds there and all tests pass (31 screen checks included); the driver tool reports the card as ready; the LED helper sent its five approved packets without errors.
- **Installed by the user on the PC with the installer:** all parts in place; the LED helper runs and turned the LED off.
- **Replug and another USB port:** the user reports that both work. In the logs: the LED helper turned the LED off after each replug, and WinUSB stayed active at the new port (5 Gb/s). No OBS session with the installed version is in OBS's log yet; the plugin file is identical to the one tested before.
- **Corrected:** the driver choice belongs to the card, not to the USB port (read me, driver tool, docs).
- **Mac:** `scripts/setup-mac.sh` passes on this branch (reported by the user; output not seen). Not run there: `render-screens` with the new grid check, and the rebuilt plugin in OBS.
- **Next (user):** merge the pull request; on the Mac, then `scripts/install-obs-plugin.sh` and a look at the picture in OBS.
- **Later:** pass-through and long recordings on Windows, the driver tool on another PC, the Linux port.
