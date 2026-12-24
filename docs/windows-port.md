# Windows port: plan and progress

Decision and reasons: `docs/decisions/023-windows-port.md`.

| Step | State |
|---|---|
| 1. Core, tools and tests build for Windows | done. All 6 test suites pass on the PC |
| 2. Look at the PC (read-only) | done: USB 3, no hub, no driver bound, OBS 33.0.3 (Steam) |
| 3. WinUSB driver for the card | done by the user, 2026-12-24 (`docs/system-changes.md`) |
| 4. First capture with `ripsawctl` (same approved packets as on the Mac) | done, 5 minutes at 1080p60; results below |
| 5. OBS plugin (`obs-ripsaw.dll`), with the status screens (decision 024) | **works in OBS 33.0.3** on the PC (user, 2026-12-24); results below |
| 6. LED helper at sign-in, installer (including the driver step for other PCs), decision 025 | done: installed on the PC by the user. Not tested: see decision 025 |
| Mac: rebuild and run the tests after the platform change | done, passes (reported by the user, 2026-12-24) |

## Step 3: give the card the WinUSB driver
In Device Manager:
1. Under **Other devices**, right-click **Razer Ripsaw** → **Update driver**.
2. **Browse my computer for drivers** → **Let me pick from a list of available drivers on my computer**.
3. Choose **Universal Serial Bus devices** → **Next**. (Not "Universal Serial Bus controllers".)
4. Choose **WinUsb Device** → **Next**. Windows warns that it can't confirm the driver matches the hardware. That's expected here → **Yes**.

Undo: right-click the device → **Uninstall device**, then replug the card.

The choice belongs to the card, not to the USB port: Windows files the card under its serial number, so it holds at every port of this PC (`OBSERVED` 2026-12-24: moved from root-hub port 2 to port 5 of another hub, same entry, WinUSB still active, 5 Gb/s). Source: Microsoft Learn, "WinUSB (Winusb.sys) installation for developers". That page also has apps find the device through a `DeviceInterfaceGUID` registry value; libusb doesn't need it: it opened the card without that value (`OBSERVED` 2026-12-24).

## Build, test and install on the PC
```powershell
powershell -ExecutionPolicy Bypass -File scripts\setup-windows.ps1
powershell -ExecutionPolicy Bypass -File scripts\install-obs-plugin.ps1              # close OBS first
powershell -ExecutionPolicy Bypass -File scripts\install-obs-plugin.ps1 -Uninstall   # removes it
```
The first script downloads the compiler and libusb (fixed SHA-256) into `%USERPROFILE%\Code\ripsaw-build`. Neither script needs administrator rights. `scripts\make-installer.ps1` builds the installer (in `%USERPROFILE%\Code\ripsaw-build\dist`) after running the first script. From Linux, `scripts/build-windows.sh` cross-builds the same files.

## Results of step 4 (2026-12-24, `OBSERVED`)
`ripsawctl session 300 rework`, source at 1920x1080 60p, no monitor on HDMI OUT:
- 18,111 frames delivered in 302.2 s; the per-second rate was 60 or 61 in every second but one (43, the count includes the start).
- 1 frame rejected (1 gap in the frame ids), 0 ring drops, 0 USB timeouts or errors, 0 recoveries. Clean stop sequence.
- Audio: 48 kHz stereo, rms 623.6 with sound playing on the source.
- The captured picture was looked at in two frames: right shapes and plausible colours. Colour accuracy was not measured.

## Results of step 5 (2026-12-24, `OBSERVED` in OBS's log)
- The plugin loads, and the picture appears about 0.3 s after the source is added (the card was already set up).
- First 3 minutes at 1080p60: 10,804 frames, 0 rejected, 0 drops, 0 USB errors, no audio gaps.
- A burst of 6 bad frames was followed by an automatic restart; the picture was back after 334 ms.
- When the HDMI signal went away, the plugin went to its quiet wait. The "No signal" screen showed, with a checkered background (fixed, decision 024).
- Second session, with the new background: the user confirmed that the "No signal" screen looks smooth and that the picture comes back.
- In that session the card itself left USB twice for about 10 to 13 seconds ("no device") and came back; both times the plugin found it again by itself and the picture returned. The user had been asked to report it if this was not the USB cable being unplugged by hand, and reported nothing (`INFERRED`: unplugged by hand).

Not tested on Windows: pass-through, longer runs, other modes.

## The session test
On the PC `test_session` first failed 3 or 4 of its 114 checks: the ones that need the simulated card to send about 500 units per second.

Cause (`OBSERVED` 2026-12-24, measured on the PC and read in the compiler kit's code): MinGW's `nanosleep` checks itself against `GetTickCount64`, which moves in steps of about 15 ms. `timeBeginPeriod(1)` doesn't change that. A 2 ms wait therefore takes 15.5 ms, and the simulated card sends only about 60 units per second. The first attempt at a fix (asking for a 1 ms timer) had no effect for this reason.

Fix: the simulated card waits with a Windows high-resolution timer (2.4 ms measured for 2 ms). With it, all 6 suites pass on the PC.

The core's own short waits (bring-up steps, polling) also take up to about 15 ms longer on Windows. They are minimum waits, and the 5-minute capture above ran with them.

## Rules
- Never let the Razer driver and WinUSB compete: don't install the Razer driver on this PC.
