# Windows port: plan and progress

Decision and reasons: `docs/decisions/023-windows-port.md`.

| Step | State |
|---|---|
| 1. Core, tools and tests build for Windows | done. On the PC 5 of 6 test suites pass; see "The session test" below |
| 2. Look at the PC (read-only) | done: USB 3, no hub, no driver bound, OBS 33.0.3 (Steam) |
| 3. WinUSB driver for the card | done by the user, 2026-12-24 (`docs/system-changes.md`) |
| 4. First capture with `ripsawctl` (same approved packets as on the Mac) | done, 5 minutes at 1080p60; results below |
| 5. OBS plugin (`obs-ripsaw.dll`), with the status screens (decision 024) | compiles; **not loaded in OBS yet** |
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
On the PC `test_session` failed 3 of 114 checks, all about transcript rotation while streaming. Likely cause (`INFERRED`): Windows rounds the simulated card's 2 ms sleeps up to about 15.6 ms, so it writes too little to trigger the rotation. The test now asks Windows for a 1 ms timer, as OBS does. **Not rerun on the PC yet.**

## Rules
- Never let the Razer driver and WinUSB compete: don't install the Razer driver on this PC.
