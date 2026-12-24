# Windows port: plan and progress

Decision and reasons: `docs/decisions/023-windows-port.md`.

| Step | State |
|---|---|
| 1. Core, tools and tests build for Windows (`scripts/build-windows.sh`) | done; not run on Windows yet |
| 2. Look at the PC (read-only) | done: USB 3, no hub, no driver bound, OBS 33.0.3 (Steam) |
| 3. WinUSB driver for the card | **needs the user's approval**, then done by the user in Device Manager |
| 4. First capture with `ripsawctl` (same approved packets as on the Mac) | after 3 |
| 5. OBS plugin (`obs-ripsaw.dll`), status screens drawn with Windows graphics instead of CoreGraphics/CoreText | open |
| 6. LED helper at sign-in, installer | open |
| Mac: rebuild and run the tests after the platform change | open, needs the Mac |

## Step 3: give the card the WinUSB driver
In Device Manager:
1. Under **Other devices**, right-click **Razer Ripsaw** → **Update driver**.
2. **Browse my computer for drivers** → **Let me pick from a list of available drivers on my computer**.
3. Choose **Universal Serial Bus devices** → **Next**. (Not "Universal Serial Bus controllers".)
4. Choose **WinUsb Device** → **Next**. Windows warns that it can't confirm the driver matches the hardware. That's expected here → **Yes**.

Undo: right-click the device → **Uninstall device**, then replug the card.

The choice belongs to this USB port: in another port, do it again. Source: Microsoft Learn, "WinUSB (Winusb.sys) installation for developers". That page also has apps find the device through a `DeviceInterfaceGUID` registry value; whether libusb needs it is to be tested (`INFERRED` from its source: no).

## Risks to measure in step 4
- Sustained 1080p60 is about 250 MB/s through WinUSB on this controller.
- Never let the Razer driver and WinUSB compete: don't install the Razer driver on this PC.
