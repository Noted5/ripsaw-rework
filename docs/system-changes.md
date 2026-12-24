# System changes

Every approved change to system or security settings (Mac and Windows PC) is logged here. CLAUDE.md requires this.

On the Mac, none of these have been needed: no `sudo`, SIP change, AMFI change, kext, or `systemextensionsctl developer` mode. The OBS plugin installs into the user's own `~/Library/Application Support/obs-studio/plugins/` and is signed ad-hoc. It changes no system setting.

| Date | Change | Who / how | Why | Undo |
|---|---|---|---|---|
| 2026-11-20 | Allow the **OBS Virtual Camera** Camera Extension (`com.obsproject.obs-studio.mac-camera-extension`, OBS Project team `2MMRE5MTB8`, shipped with OBS 33.0.1). Before: `[activated waiting for user]`. | The user, in System Settings → General → Login Items & Extensions → Camera Extensions | Phase 5 system-wide camera (decision 011) | Turn it off in the same pane, or uninstall OBS |
| 2026-11-22 | Per-user **LaunchAgent** `local.ripsaw.led-agent` (`~/Library/LaunchAgents/local.ripsaw.led-agent.plist`), running `~/Library/Application Support/ripsaw/ripsaw-led-agent` (ad-hoc signed, arm64). No sudo, user session only. | Claude, with the user's approval ("Both: yes"), via `scripts/install-led-agent.sh` | Item 16: LED off when the card is plugged in while OBS isn't using it | `scripts/uninstall-led-agent.sh` |
| 2026-12-24 | **Windows PC:** the card (`1532:0D00`) uses Microsoft's in-box **WinUSB** driver. Before: no driver (problem code 28). Applies to this card at every USB port of the PC. | The user, in Device Manager, after approving it ("Approve WinUSB") | Lets libusb open the card (decision 023) | Device Manager: right-click the device, **Uninstall device**, then replug the card |
| 2026-12-24 | **Windows PC:** sign-in entry `RipsawLedHelper` (`HKCU\Software\Microsoft\Windows\CurrentVersion\Run`), which starts `%LOCALAPPDATA%\Programs\Ripsaw for OBS\ripsaw-led-agent.exe`. User account only, no administrator rights. | The user, by running the installer | LED off when OBS isn't using the card (decision 025) | Windows Settings > Apps > Installed apps > Ripsaw for OBS > Uninstall |
