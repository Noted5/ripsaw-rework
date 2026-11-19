# Mission: make the Razer Ripsaw capture card work natively on Apple-silicon macOS

Read `CLAUDE.md` first. It holds the standing safety rules, and they apply to everything below.

## 1. The goal, and one correction to the premise

**Goal:** the Razer Ripsaw (model RZ20-0178, USB `VID 0x1532 / PID 0x0D00`) delivers live HDMI video and audio on this MacBook (Apple silicon, native arm64, no Razer Synapse, no Rosetta). It must be usable in **OBS Studio** and, if reachable, in **QuickTime Player** and other apps through the standard camera path.

**Correction:** the request was phrased as "make an ARM version of the Windows drivers". That cannot be done, for two reasons:
1. `Ripsawx64.sys` is a Windows NT kernel-streaming binary. macOS cannot load it, and there is no source to recompile.
2. Windows on Arm cannot load x64 kernel drivers either (Microsoft says it emulates user-mode code only). So a Parallels Windows ARM VM on this Mac will not run the real driver.

What *can* be done is to **learn what the Windows driver tells the hardware**, then write a new userspace macOS implementation of that conversation. The Windows files are a specification to study. They are not something to port. Everything below follows from that.

This is a reverse-engineering project and success is not guaranteed. The plan therefore has **go/no-go gates**. At each gate, report honestly and stop if the evidence says the next phase cannot work.

## 2. What is already known

Facts from the files in `Razer_Ripsaw_Driver/` (I checked these; re-verify anything you build on):

| Fact | Source |
|---|---|
| Device ID `USB\VID_1532&PID_0D00`; device name "Razer Ripsaw Game Capture Card" | `Ripsawx64.inf` |
| INF header: "Installation inf file for Razer USB3.0 HD Capture series"; driver version 3.3007.64.78, dated 2017-04-19; class `Media` | `Ripsawx64.inf` |
| It is a **kernel-streaming (WDM/KS) minidriver**: the INF includes `ks.inf`, `kscaptur.inf`, `ksfilter.inf`, `wdmaudio.inf`, `bda.inf`. There is **no** `usbvideo.inf`, so Windows does not treat it as UVC. | `Ripsawx64.inf` |
| The `.sys` imports `USBD.SYS` (`USBD_CreateConfigurationRequestEx`, `USBD_ParseConfigurationDescriptorEx`) and `ks.sys` (`KsCreateFilterFactory`, `KsPin*`, `KsStreamPointer*`). It talks to USB directly through URBs. | `Ripsawx64.sys` strings |
| The PDB path contains `gc550_razer\...\avs_capture\...\avmu364.pdb`. The Ripsaw is a rebranded **AVerMedia Live Gamer Extreme (GC550)**; TechCrunch's update says the same. | `.sys` strings, TechCrunch 2016-03-29 |
| Chips named in the driver's debug strings (roles inferred): ITE **IT6603** (HDMI receiver), Analog Devices **ADV7604** (analog and video receiver), TI **3101** (audio codec), **PCA9539A** (I²C GPIO expander), and an **FPGA** with a readable version register. `I2CSubSend` / `I2CSubRecv` helpers suggest the host tunnels I²C to those chips over USB. | `.sys` strings |
| Input handling in strings: colour spaces RGB24 and YUY2 4:2:2; resolutions from 640×480 up to 1920×1080; 24/25/30/50/60 Hz (progressive and interlaced); receiver audio 2–8 ch, 32–192 kHz; AVI/Audio InfoFrame handling; **EDID hot-plug handling**; HDCP and Macrovision detection; the driver itself substitutes the four `Ripsaw_custom_*.bmp` images for no-signal / HDCP / out-of-range / content-protection | `.sys` strings, folder contents |
| `Razer_Ripsaw_Driver.zip` matches the extracted folder byte for byte (all 14 files) | SHA-256 comparison |
| Other files: `DPInst_amd64.exe`, `RemoveDriver.exe`, `RipsawUSBPortChecker.exe` (Windows installer utilities; do not run), two `PropPage*.ax` and `MVDetection64.ax` (DirectShow property pages and Macrovision detection; low value), `ripsawx64.cat` (signature catalog) | folder listing |

Hardware and environment facts supplied by the user:
- The device is plugged into this MacBook. macOS **Location ID `0x02230000`** was reported. Treat it as a hint. A location ID encodes the physical port or hub path and **changes if the port, hub or cable changes**. Identify the device by VID/PID (and serial, if any), never by location ID.
- Razer's own support thread says there are no Mac drivers, and mentions in one line that some users got it working in OBS on MacBooks, with no detail. **Do not rely on that.** Phase 0 settles it with evidence.

## 3. Unknowns that decide the project

Resolve these in order. Do not design past an unresolved unknown.
1. How does the card enumerate on macOS (interfaces, classes, endpoints, speed)? Does any Apple driver bind to it?
2. Is any part of it UVC or UAC class-compliant? (If yes, the project mostly disappears.)
3. Is the FPGA configured by onboard flash at power-up, or does the host upload firmware or a bitstream? (This decides whether a driver must carry firmware.)
4. What is the exact video stream format on the bulk or isochronous endpoint: pixel format, line packing, frame delimiters, headers, padding, error flags?
5. How is audio carried: its own endpoint, or interleaved with video?
6. What is the exact start-up and stream-start sequence of control requests, including EDID, input selection and mode detection?

## 4. Phases and gates

Work in this order. Use the `research-spike-and-poc` approach: timebox each spike, state its exit criteria first, and write the result down whether it succeeded or failed.

### Phase 0: Ground truth on this Mac (about an hour; read-only)

0. Detect the environment and record it in `docs/environment.md`: `sw_vers`, `uname -m`, `xcodebuild -version`, `clang --version`, `brew --prefix`, `csrutil status`, `systemextensionsctl list`, `system_profiler SPUSBDataType`, free disk space. Check network access before planning installs.
1. Install tooling only after saying what you are installing: `brew install libusb cmake pkg-config ffmpeg` (and Ghidra with a JDK, see section 7). If the network is blocked, say so and ask the user to unblock it.
2. Enumerate the device. Capture the full output to `docs/device-enumeration.md`:
   - `ioreg -p IOUSB -l -w0 -r -n "<device name>"` and `ioreg -r -c IOUSBHostDevice -l -w0`, filtered for VID `0x1532` / PID `0x0D00` (5426 / 3328 decimal).
   - Device descriptor, **every** configuration, interface and endpoint descriptor (with a small libusb program or `lsusb`-style dump): interface class/subclass/protocol, endpoint addresses, transfer types, `wMaxPacketSize`, SuperSpeed companion descriptors (burst size, streams), and string descriptors (including serial number).
   - Negotiated link speed. It **must** be SuperSpeed (5 Gb/s). If it is High Speed (480 Mb/s), fix that first: direct port, original cable, no hub or dock, then recheck. A fallback to USB 2 would otherwise look like a "driver bug" later.
   - Which driver, if any, is attached (`ioreg` shows `IOUserClientClass`, kext or dext children; `kmutil showloaded` for kexts; `systemextensionsctl list`).
   - Whether macOS sees it as a camera: `system_profiler SPCameraDataType`, and a 20-line Swift or `ffmpeg -f avfoundation -list_devices true -i ""` check.
   - Check the card's power: it must be on a USB 3.0 port that can supply enough current. Note whether the LED state changes with HDMI input.
3. Decide **Gate G0**:
   - **G0-A: the device exposes a UVC video interface and shows up as a camera** → **no driver is needed.** Stop building. Write `docs/diagnosis-and-recipe.md`: why OBS or QuickTime might not show it (Camera permission in System Settings → Privacy & Security, wrong source type in OBS, requested format or fps unsupported, no HDMI signal, protected content, cable or port), the exact working OBS settings, and a QuickTime recipe. Test with a real HDMI source and report.
   - **G0-B: only vendor-specific (class `0xFF`) interfaces and nothing binds to them** → continue to Phase 1. This is the expected result.
   - **G0-C: it enumerates differently from what the INF implies** (a bootloader PID, a different VID/PID, only some interfaces) → record it, replug and compare states, then stop and ask the user before going on.
4. Batch your questions to the user **once**, after G0, with `AskUserQuestion`:
   - What exactly happens now in OBS and QuickTime (does it appear under Video Capture Device)?
   - Is a real x64 Windows PC available, even briefly, for a USB capture (Phase 2)?
   - Which HDMI source can be used for testing (console, PC, second Mac, Raspberry Pi), and at which resolutions?
   - Is there a paid Apple Developer Program account (decides how the Camera Extension can be signed and installed; Phase 5)?
   - Whether the user will accept disabling SIP for DriverKit development if it ever becomes necessary (default: **no**).

### Phase 1: Static analysis of `Ripsawx64.sys` (core of the project)

Work on a copy in `re/input/`. Use Ghidra (headless or GUI) driven through the GhidraMCP server if it is connected. Radare2 (`r2mcp`) is a good second opinion on hard functions.

1. Import as PE64 x86-64. Run auto-analysis. Apply the Windows driver data-type archives (WDM, KS, USBD) so `URB` structures and `IRP` handling decode properly. Pull in the PDB-style names from strings: the debug format strings (`CRXADV7604::...`, `IT6603`, `I2CSubSend`) are a free symbol table. Use them to name functions.
2. Find the USB layer. Locate every place the driver builds a URB and submits it (`IRP_MJ_INTERNAL_DEVICE_CONTROL` with `IOCTL_INTERNAL_USB_SUBMIT_URB`). Catalogue each URB function code used: `SELECT_CONFIGURATION`, `CONTROL_TRANSFER` / `VENDOR_DEVICE` / `VENDOR_INTERFACE`, `BULK_OR_INTERRUPT_TRANSFER`, `ISOCH_TRANSFER`, `PIPE_REQUEST` (reset/abort). For each control transfer record `bmRequestType`, `bRequest`, `wValue`, `wIndex`, `wLength` and direction, and the **calling function and purpose**.
3. Build `docs/protocol-spec.md` as a living document, section by section, each item tagged `OBSERVED` / `INFERRED` / `GUESSED` with the address of the supporting function in the Ghidra project:
   - Control request catalogue (the I²C tunnel, GPIO, register read/write, FPGA registers).
   - Device initialisation order, with power sequencing of the receiver chips.
   - **EDID**: where the EDID blob comes from (likely embedded in `.data`/`.rdata`), how it is written to the HDMI receiver, and when (hot-plug). Extract the blob byte for byte. Consoles refuse to output 1080p60 without a valid EDID, so this is a hard dependency.
   - Input detection: how resolution, frame rate, colour space, colour range and the AVI InfoFrame are read back and interpreted.
   - Stream start/stop, and what frames look like on the wire: pixel format, byte order, line stride, frame header or footer markers, how frame boundaries and dropped data are signalled, and what endpoint and transfer size the driver uses. Follow the `KsPin*` / `KsStreamPointer*` path: it shows how raw USB buffers become frames.
   - Audio path: source, sample format, endpoint, packetisation, and how the driver keeps it in sync with video.
   - Error and status registers, including the **FPGA version register** (`FPGA version = 0x%02X`) and the "FPGA workaround" branch. Find out what that workaround is, as it may be needed on every start.
   - HDCP and no-signal signalling (the driver swaps in bitmaps; find the trigger condition).
4. Look for embedded firmware. Scan `.sys` for large high-entropy blobs (`binwalk`, an entropy plot, large `.data` / `.rdata` sections, PE resources) and for upload routines (a loop of control or bulk writes from a static buffer). A bitstream or firmware found here changes the project: record size, hash and the upload sequence, and **apply Gate G1**.
5. Use public documentation for the chips instead of guessing: the Linux kernel's `adv7604` driver and ADI's ADV7604 programming guide; ITE IT6603 / IT6604 public material; TI audio codec datasheet; PCA9539A datasheet. Treat register names from those documents as hints, not as proof of how this board wires them.
6. Parallelise when it helps: one subagent per subsystem (control requests, stream format, audio, EDID/firmware), each writing only to its own section of the spec, then reconcile. Do not let two agents edit the same file.

**Gate G1 (end of Phase 1):** state in `STATUS.md`, with evidence, whether a plausible start-up sequence and stream format were recovered, and what is still `GUESSED`. If the driver uploads firmware or a bitstream, say whether it can be reproduced from what is in the `.sys`. If it is encrypted, compressed with an unknown scheme, or derived at runtime from a secret, **stop and report**.

### Phase 2: Dynamic evidence (strongly recommended, needs the user)

Static analysis tells you what the driver *can* do. A real trace tells you what it *does*.

- **Do not use a Parallels, VMware or UTM Windows ARM VM on this Mac for the real driver.** It cannot load an x64 kernel driver, so it would prove nothing.
- Best option: an **x64 Windows 10/11 PC** with the Razer driver installed (from the folder; `DPInst` or the INF) on a native USB 3.0 port, with Wireshark + **USBPcap** capturing the card's bus. Write `docs/windows-capture-guide.md` with exact steps, then ask the user to run them:
  1. Capture the card **unplugged → plugged in**, driver loading, no HDMI. (Enumeration and init.)
  2. Capture with HDMI connected at **1080p60**, start preview in OBS (video capture device), run 30 s, stop.
  3. Repeat at **720p60** and **1080p30**.
  4. Capture **HDMI unplugged and replugged** during streaming, and a **no-signal** state.
  5. If a protected source is available, capture one **HDCP** attempt.
  6. Save as `.pcapng`, with a note of what the user did at each timestamp. Do not edit the files.
- Analyse the traces with Wireshark/`tshark` (the Wireshark MCP server, if connected). Diff the control-request sequence against the static catalogue. Anything seen on the wire and missing from the spec is a spec bug; fix the spec.
- No Windows x64 PC available: say so, continue with Phase 3 on static evidence alone, and mark all affected spec items `INFERRED`. Expect more trial and error. Also tell the user the practical alternative: run the card on any x64 Windows machine and send video to the Mac over NDI or SRT with OBS.
- An alternative on this Mac is a hardware USB protocol analyser. Mention it only if the user asks.

### Phase 3: Safe probing and a command-line capture prototype

Goal: prove the protocol by capturing real frames on the Mac with no UI.

1. **Write allowlist first.** Create `docs/write-allowlist.md` listing the exact control writes the spec and traces show as part of the normal start-up and stream-start sequence (request, value, index, payload). Nothing else may be written to the device. Each entry cites its evidence. If an entry could touch flash or firmware, it is not allowed without the user's explicit approval.
2. Build `ripsawctl` (C17, libusb 1.0, arm64) in small steps. After each step, run it on the real device and commit:
   1. `list`: find the device by VID/PID, print descriptors, link speed, and whether the interface can be claimed. Confirm the interface is claimable without a driver or dext (`libusb_claim_interface`; handle `LIBUSB_ERROR_ACCESS` / `BUSY`).
   2. `probe`: read-only requests only (version registers, FPGA version, input status). Compare with the spec.
   3. `init`: the allowlisted bring-up sequence, with `--dry-run` that prints without sending. Check every result code.
   4. `edid`: program the EDID per the spec, then verify the source now offers the expected modes (the HDMI source must re-read EDID: hot-plug).
   5. `status`: detect signal, resolution, frame rate, colour space and range, HDCP.
   6. `capture`: start the stream, read transfers, parse frames, write raw video (and audio) to a file or stdout.
3. Verify frames visually and numerically, not by "no errors":
   - `ffplay -f rawvideo -pixel_format <yuyv422|nv12|bgr24> -video_size 1920x1080 -framerate 60 -`
   - Feed a known pattern (SMPTE bars or a flat colour ramp) from the HDMI source and check that the pixels match the expected values: no green/pink tint (wrong chroma order), no skew (wrong stride), no tearing or rolling (bad frame sync), correct colours (limited vs full range, BT.601 vs BT.709).
   - Count frames over 60 s; the rate must equal the source rate, with the counter of dropped or corrupt frames at zero.
4. **Throughput and robustness** (this is where "works" becomes "stable"):
   - Raw 1080p60 YUY2 is ≈ **249 MB/s** (1920×1080×2×60); NV12 is ≈ 187 MB/s; 720p60 YUY2 ≈ 111 MB/s. USB 3.0 gives roughly 350–450 MB/s in practice. There is little headroom, so **use many outstanding asynchronous transfers** (start with 16–32 transfers of 256 KB–1 MB, tune by measurement), one dedicated I/O thread running `libusb_handle_events_timeout`, no per-transfer allocation, no copy until the frame is complete, and a ring buffer of frames with an explicit, counted drop policy (drop the oldest, never block the USB thread).
   - If endpoints are isochronous, check libusb's macOS backend behaviour for isochronous transfers on SuperSpeed first. If it is inadequate, go to `IOUSBHost` directly.
   - Handle: stalled endpoint (`libusb_clear_halt`), transfer timeouts, partial frames, resync on the next frame marker, short packets, device reset, **hot-unplug** (`LIBUSB_ERROR_NO_DEVICE` must end the session cleanly, with no crash and no zombie threads), HDMI renegotiation mid-stream (new resolution), no-signal, HDCP.
   - Keep the process awake and responsive: raise I/O thread QoS (`QOS_CLASS_USER_INTERACTIVE`), disable App Nap and idle sleep while streaming (`ProcessInfo.beginActivity` or an `IOPMAssertion`), and test sleep/wake: the stream must end cleanly or resume.
   - Timestamp every frame and audio chunk with the host monotonic clock (`mach_absolute_time`) at transfer completion. The USB audio clock will drift against video, so plan audio resampling or drift compensation instead of assuming equal clocks.
5. **Gate G2:** 10 minutes of continuous 1080p60 capture with a verified-correct picture, zero dropped frames, zero USB errors, and clean stop/start 20 times in a row. If it only works at 720p, or only intermittently, report it; do not keep stacking features on an unstable base.

### Phase 4: The reusable core and the OBS Studio source

1. Refactor `ripsawctl` into **`libripsaw`**: device discovery and hot-plug notification, session state machine (idle → init → streaming → error → recovering), mode detection and change events, frame and audio callbacks, counters. No UI dependencies. Put the USB layer behind a transport interface with two implementations: real (libusb) and **replay** (a recorded transcript plus recorded raw streams). Tests run on replay, so most of the code is testable without hardware.
2. Build an **OBS Studio video source plugin** (native arm64) on `obs-plugintemplate`. It loads `libripsaw`, registers a source "Razer Ripsaw", delivers frames with `obs_source_output_video2` (or the async video API), sets the correct colour format and range, and delivers audio through the audio API. Check the current plugin folder, bundle layout and code-signing requirements in OBS's documentation for the installed OBS version before building (Context7 or the OBS docs). Do not assume them from memory. Use ad-hoc or development signing, and say exactly what the user must allow in System Settings.
3. If the plugin route is blocked for any reason, a documented fallback is acceptable: run `ripsawctl capture` and pipe raw video and audio through `ffmpeg` into a local feed OBS can read (named pipe, SRT or NDI loopback). It adds latency; note it.
4. Provide `scripts/install-obs-plugin.sh` and an uninstall script. Both must be idempotent and print what they changed.

### Phase 5: System-wide camera (QuickTime Player, Safari, Zoom, Photo Booth)

OBS accepts a custom plugin. QuickTime does not, so it needs the device to appear as a camera through **CoreMediaIO**.

- Build a **CoreMediaIO Camera Extension** (`CMIOExtension`, Swift) plus a small host app that installs it and runs `libripsaw`. The host app captures from the card and passes frames to the extension through shared memory or XPC. Do **not** build a DAL plug-in: Apple deprecated DAL plug-ins in macOS 12.3 in favour of Camera Extensions.
- Before writing code, confirm from Apple's current documentation what signing and entitlements are required to install a system extension on the user's macOS version, and whether a free Apple Developer account is enough. Report the result. If a paid account is needed and unavailable, say so and stop that phase. OBS may then be the supported route.
- If `libusb` cannot claim the interface because an Apple driver binds to it, a DriverKit dext (`USBDriverKit`) becomes the way to claim it. It needs an Apple-granted entitlement or SIP-disabled developer mode. Do **not** go down that path without the user's explicit approval.
- Audio is separate: a CoreAudio device needs an `AudioServerPlugIn`. Treat it as an optional last step. OBS already gets audio from the plugin.

## 5. Quality bar ("done" means all of these, with evidence)

- `file` on every shipped binary reports arm64 only. No Rosetta and no x86 helpers.
- 1080p60 capture for 30 minutes: zero dropped frames and zero USB errors in the counters, picture verified against a test pattern at the start and the end.
- Works at every mode the card supports and the user tests (at least 1080p60, 1080p30, 720p60), and switching mode at the source mid-stream recovers on its own within 3 seconds.
- Unplug and replug the card, and unplug and replug HDMI, 20 times each: no crash, no hang, no manual restart.
- Sleep and wake the Mac during a session: ends or resumes cleanly.
- 100 start/stop cycles: no leaked threads, memory or file descriptors (check with `leaks`, `lsof -p`, and Instruments).
- End-to-end latency in OBS under 100 ms, measured with a stopwatch or LED on screen photographed at the source and the preview. Report the number you actually measured.
- A parser fuzz run (libFuzzer or AFL++) of at least 30 minutes with no crashes. A device is untrusted input, so malformed frames must never crash the app.
- Tests: unit tests for the frame parser and protocol encoders on recorded fixtures; replay tests for the session state machine; a soak test script; a one-page `docs/test-report.md` with real numbers, not "passes".
- Docs: `README.md` (what works, what does not, install and uninstall), `docs/protocol-spec.md`, `docs/device-enumeration.md`, ADRs, `docs/system-changes.md`, `NOTICE` (this is an independent interoperability implementation, not affiliated with Razer or AVerMedia).

## 6. How to report and when to ask

- Work autonomously inside a phase. Update `STATUS.md` after each block (proven, unproven, next, what the user must do).
- Stop and ask at: G0, G1 (if it changes feasibility), the Windows capture (Phase 2), any system security or `sudo` change, any write outside the allowlist, G2 failure.
- Plain-language reports: say what was proven, with the command or file as evidence, and what is still a guess. Never write "should work". Write "worked in test X at Y" or "not yet tested".
- If a gate fails, give the user a ranked list of real options and their trade-offs instead of silently changing the goal. The likely options are (a) borrow an x64 Windows machine and send the stream over the network, (b) accept a reduced mode, (c) replace the card with a class-compliant UVC capture device, which works on macOS without drivers.

## 7. Tooling reference

Use what is connected; install the rest after saying so.

| Need | Tool |
|---|---|
| Disassembly and decompilation of the `.sys` | **Ghidra** (`brew install --cask ghidra`, needs a JDK) with **GhidraMCP** (LaurieWired); `r2mcp` (radare2) as a second opinion |
| USB trace analysis | **Wireshark** / `tshark`; **Wireshark-MCP** if connected |
| USB access and descriptors on the Mac | `ioreg`, `system_profiler`, **libusb 1.0** (`brew install libusb`) |
| Library docs without guessing | **Context7** (libusb `/libusb/libusb`, obs-studio, Apple frameworks); `WebFetch` on developer.apple.com |
| Raw video verification | `ffmpeg` / `ffplay` |
| Build | CMake, Xcode command-line tools; Xcode itself for the Camera Extension |
| Quality | `clang-tidy`, sanitizers, libFuzzer, `leaks`, Instruments |

Skills to invoke at the right moment (names as in this Claude Code setup; if one is missing, follow its intent): `research-spike-and-poc`, `spec-driven-development`, `planning-and-task-breakdown`, `source-driven-development`, `test-driven-development`, `debugging-and-error-recovery` (or `systematic-debugging`), `security-and-hardening`, `performance-optimization`, `git-workflow-and-versioning`, `documentation-and-adrs`, `context-engineering` (this will be a long session: keep notes in `STATUS.md` and the spec so that nothing depends on chat memory), `verification-before-completion`, `dispatching-parallel-agents`, `senior-engineering-partner` (Swift/Apple platforms).

## 8. Start now

1. Read `CLAUDE.md`, then this file. Make a task list from the phases.
2. Create `STATUS.md`, `docs/`, `re/input/`, `captures/`, and a `.gitignore`. Copy the Razer files to `re/input/` (the originals stay untouched).
3. Run Phase 0 and report the G0 result with the evidence before doing anything else.
