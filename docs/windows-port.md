# Windows port: plan and progress

Decision and reasons: `docs/decisions/023-windows-port.md`.

| Step | State |
|---|---|
| 1. Core, tools and tests build for Windows | done. On the PC 5 of 6 test suites pass; see "The session test" below |
| 2. Look at the PC (read-only) | done: USB 3, no hub, no driver bound, OBS 33.0.3 (Steam) |
| 3. WinUSB driver for the card | done by the user, 2026-12-24 (`docs/system-changes.md`) |
| 4. First capture with `ripsawctl` (same approved packets as on the Mac) | done, 5 minutes at 1080p60; results below |
| 5. OBS plugin (`obs-ripsaw.dll`), with the status screens (decision 024) | the status screens pass all 26 checks on the PC (1.05 ms per frame); the plugin itself is **not loaded in OBS yet** |
| 6. LED helper at sign-in, installer (including the driver step for other PCs) | open |
| Mac: rebuild and run the tests after the platform change | open, needs the Mac |

## Step 3: give the card the WinUSB driver
In Device Manager:
1. Under **Other devices**, right-click **Razer Ripsaw** → **Update driver**.
2. **Browse my computer for drivers** → **Let me pick from a list of available drivers on my computer**.
3. Choose **Universal Serial Bus devices** → **Next**. (Not "Universal Serial Bus controllers".)
4. Choose **WinUsb Device** → **Next**. Windows warns that it can't confirm the driver matches the hardware. That's expected here → **Yes**.

Undo: right-click the device → **Uninstall device**, then replug the card.

The choice belongs to this USB port: in another port, do it again. Source: Microsoft Learn, "WinUSB (Winusb.sys) installation for developers". That page also has apps find the device through a `DeviceInterfaceGUID` registry value; libusb doesn't need it: it opened the card without that value (`OBSERVED` 2026-12-24).

## Build, test and install on the PC
```powershell
powershell -ExecutionPolicy Bypass -File scripts\setup-windows.ps1
powershell -ExecutionPolicy Bypass -File scripts\install-obs-plugin.ps1              # close OBS first
powershell -ExecutionPolicy Bypass -File scripts\install-obs-plugin.ps1 -Uninstall   # removes it
```
The first script downloads the compiler and libusb (fixed SHA-256) into `%USERPROFILE%\Code\ripsaw-build`. Neither script needs administrator rights. From Linux, `scripts/build-windows.sh` cross-builds the same files.

## Results of step 4 (2026-12-24, `OBSERVED`)
`ripsawctl session 300 rework`, source at 1920x1080 60p, no monitor on HDMI OUT:
- 18,111 frames delivered in 302.2 s; the per-second rate was 60 or 61 in every second but one (43, the count includes the start).
- 1 frame rejected (1 gap in the frame ids), 0 ring drops, 0 USB timeouts or errors, 0 recoveries. Clean stop sequence.
- Audio: 48 kHz stereo, rms 623.6 with sound playing on the source.
- The captured picture was looked at in two frames: right shapes and plausible colours. Colour accuracy was not measured.

Not tested on Windows: pass-through, replugging the card, longer runs, other modes.

## The session test
On the PC `test_session` failed 3 or 4 of its 114 checks: the ones that need the simulated card to send about 500 units per second.

Cause (`OBSERVED` 2026-12-24, measured on the PC and read in the compiler kit's code): MinGW's `nanosleep` checks itself against `GetTickCount64`, which moves in steps of about 15 ms. `timeBeginPeriod(1)` doesn't change that. A 2 ms wait therefore takes 15.5 ms, and the simulated card sends only about 60 units per second. The first attempt at a fix (asking for a 1 ms timer) had no effect for this reason.

Fix: the simulated card waits with a Windows high-resolution timer (2.4 ms measured for 2 ms). **Not rerun on the PC yet.**

The core's own short waits (bring-up steps, polling) also take up to about 15 ms longer on Windows. They are minimum waits, and the 5-minute capture above ran with them.

## Rules
- Never let the Razer driver and WinUSB compete: don't install the Razer driver on this PC.
