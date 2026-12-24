# 025: Windows installer, driver step and LED helper (2026-12-24)

## Context
On the user's PC the WinUSB driver was chosen by hand in Device Manager (decision 023). Another PC needs it again. (This first said "another port" too. That was wrong: Windows files the card under its serial number, so the choice holds at every port. `OBSERVED` 2026-12-24.) The LED helper and a normal installer were still missing.

## Options for the driver step
1. An INF of our own for `1532:0D00`. It needs a signed catalog: a paid certificate plus Microsoft's signing, or a self-signed certificate added to the PC's trusted certificates (what Zadig does). The second weakens the PC's security.
2. Instructions only.
3. **Do in code what Device Manager does (chosen).** `ripsaw-driver.exe` selects the generic "WinUsb Device" entry in Windows' own `winusb.inf` for this one device and installs it with `DiInstallDevice` (Microsoft Learn: installs a preinstalled driver on a specified device). No driver file and no certificate is added. Windows asks for administrator permission once.

The entry is found by its ID `USB\MS_COMP_WINUSB`, not by its name, so it doesn't depend on Windows' language. If the card already has another driver (Razer's), the tool changes nothing and explains how to remove it. The manual steps stay in "Read me.txt" as a fallback.

## Installer
- NSIS, because it comes with the compiler kit and makes one small `.exe`. Installs for the current user without administrator rights: the plugin in `C:\ProgramData\obs-studio\plugins`, the tools in `%LOCALAPPDATA%\Programs\Ripsaw for OBS`, an entry in Windows' app list for uninstalling.
- Unsigned, so Windows shows "Windows protected your PC" when it was downloaded. "Read me.txt" explains it.
- `scripts/make-installer.ps1` builds it after all tests pass. It contains no Razer data.

## LED helper on Windows
The same program as on the Mac, with these differences:
- started at sign-in through the user's `Run` registry key, only if chosen in the installer;
- no window; it writes `led-agent.log` itself;
- one copy per session, and `--stop` ends it cleanly, so an update doesn't interrupt a USB transfer;
- it asks Windows only about this one device every 2 seconds, instead of listing all USB devices through libusb.

It sends the same approved LED packets (batch L2) as on the Mac, nothing new.

## Check
- On the user's PC (2026-12-24): `scripts/make-installer.ps1` builds everything, all tests pass, and it makes a 0.4 MB installer.
- `ripsaw-driver --check` reports the card as ready and finds the entry "WinUsb Device" from Microsoft in `winusb.inf`.
- `ripsaw-led-agent --once` sent the five approved LED packets; all succeeded (transcript). The user confirmed that the light went off.
- The user ran the installer (17:55). All files, the app entry, the Start menu entries and the sign-in entry are in place, and the installed plugin is identical to the built one. The LED helper started, found the card and turned the LED off within 3 s. It uses 1 MB of memory and 0.08 s of CPU time so far.
- The LED helper turned the LED off after each replug that evening (17:58 and 18:05), also at another USB port.
- **Not tested on Windows yet:** the helper after a new sign-in, `--stop` and updating over an existing installation, uninstalling, and the driver tool's installation. That needs another PC, or removing the device in Device Manager first.
