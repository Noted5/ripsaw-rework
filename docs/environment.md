# Environment (recorded 2026-11-19)

| Item | Value | Command |
|---|---|---|
| macOS | 27.2.1 (build 26B131) | `sw_vers` |
| CPU arch | arm64 | `uname -m` |
| Host controller | AppleT6000USBXHCI (M1 Pro/Max class) | `system_profiler SPUSBHostDataType` |
| Xcode | 27.2 (27B52) | `xcodebuild -version` |
| Compiler | Apple clang 21.0.0, target arm64-apple-darwin27.2.0 | `clang --version` |
| Homebrew | `/opt/homebrew` | `brew --prefix` |
| CMake | 4.4.4 (already installed) | `cmake --version` |
| pkg-config | pkgconf 3.0.8 (already installed) | `pkg-config --version` |
| libusb | 1.0.30 (already installed) | `brew list --versions libusb` |
| ffmpeg | installed this session with `brew install ffmpeg` | |
| git | 2.54.0 | `git --version` |
| SIP | enabled | `csrutil status` |
| Free disk | 50 GiB of 460 GiB | `df -h /` |
| Network | reachable (formulae.brew.sh returned HTTP 200) | `curl` |

## System extensions present (`systemextensionsctl list`)
- `com.obsproject.obs-studio.mac-camera-extension` 32.2.1 (OBS Virtual Camera): state *activated waiting for user*. So OBS 32.2.1 is installed. The virtual camera was never approved; it is unrelated to the Ripsaw.
- Corsair VirtualHIDDeviceDriver and seven DevGuru Samsung DriverKit dexts: enabled. None of them is bound to the Ripsaw (see `docs/device-enumeration.md`).
- No developer mode was enabled, and nothing was changed.

## Installed for Phase 1 (2026-11-19)
- `brew install openjdk@21` (21.0.13.1).
- `brew install ghidra`: Ghidra 12.2. It is a formula now (the cask no longer exists), and it pulled in `openjdk@25` as a dependency. Headless analyser: `$(brew --prefix ghidra)/libexec/support/analyzeHeadless`.
- Ghidra project and decompiled output: `~/Code/ripsaw-build/ghidra/` (outside the repo, because it contains decompiled Razer code). Scripts used: `ExportAll.java`, `VtableFuncs.java` in `~/Code/ripsaw-build/ghidra/scripts/`.
- To uninstall: `brew uninstall ghidra openjdk@25 openjdk@21`.
