# 020: An installer package for other Macs (2026-11-25)

## Context
The user wants to use the card on another Mac, with everything installed in one go: the plugin, the LED helper and the tools. Before this, everything was built from source by `scripts/install-obs-plugin.sh` and `scripts/install-led-agent.sh`. The helper tools also linked Homebrew's libusb dynamically (`/opt/homebrew/opt/libusb/...`), so they would not run on a Mac without Homebrew.

## Options
1. A signed `.pkg`. That needs an Apple Developer ID. A per-user `.pkg` (installing into the home folder) also handles LaunchAgent loading awkwardly.
2. **A folder with `Install.command` / `Uninstall.command` scripts (chosen).** Everything installs per user, with no admin password and nothing outside the home folder, the same as the existing scripts.

## Choice
- `-DRS_STATIC_LIBUSB=ON` links libusb into `ripsaw-led-agent` and `ripsawctl` (the plugin already did this). Minimum macOS is 26.0, set by the Homebrew static libusb, the same as the plugin.
- `scripts/make-installer.sh` does the following:
  - runs the tests and the status-screen check;
  - builds the release plugin and the static tools;
  - adds the pinned EDID and signs ad hoc;
  - checks that every binary is arm64 and depends only on macOS and OBS;
  - writes `payload/VERSION`;
  - zips `~/Code/ripsaw-build/dist/Ripsaw for OBS` and copies the zip to the Desktop.
- `installer/Install.command` checks for Apple silicon, macOS 26 or later and OBS 33. It removes the quarantine flag, waits for OBS to close, installs the plugin and tools, asks about the LED helper and loads it with `launchctl`. `Uninstall.command` removes it all and asks before deleting the logs.
- Gatekeeper on the other Mac: unsigned scripts need "Open Anyway" (or `zsh Install.command`). This is explained in "Read me.txt".

## Check
The installer was tested in a throwaway home folder (launchctl and the OBS check stubbed out), with a quarantine flag set on the plugin binary:
- fresh install: plugin signature OK, quarantine removed, EDID hash matches, LaunchAgent plist valid, `ripsawctl` runs;
- reinstall without the helper: the old helper is removed;
- uninstall: nothing left.

Not tested: a real second Mac (Gatekeeper prompt, USB accessory prompt).

## Note
The package contains the EDID from Razer's driver. It is for the user's own Macs and must not be published. The zip is never committed.
