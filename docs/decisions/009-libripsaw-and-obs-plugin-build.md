# 009: libripsaw session API and how the OBS plugin is built

## Context
Phase 4 needs a reusable core (`libripsaw`) and an OBS Studio source plugin, native arm64. The installed OBS is 33.0.1 (arm64, Developer ID signed, hardened runtime with `com.apple.security.cs.disable-library-validation`, so ad-hoc signed plugins can load). OBS docs (Context7: `obsproject/obs-studio`, `PluginModuleLoader_MacOS.mm`): third-party plugins on macOS are `.plugin` bundles in `~/Library/Application Support/obs-studio/plugins/<name>.plugin/Contents/{MacOS,Resources}`. Legacy `.so` plugins are skipped on Apple silicon. Async video sources use `OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO` with `obs_source_output_video()` / `obs_source_output_audio()`.

## libripsaw (done)
- `src/core/bringup.{h,c}`: `rs_bringup()`, the C version of the bring-up script (video, audio, pass-through, only missing steps, every step guarded). `scripts/ripsaw-up.sh` now calls `ripsawctl up`.
- `src/core/session.{h,c}`: `rs_session_*`. A worker thread runs open → bring-up → stream. Video frames (UYVY 1920×1080) and audio (int16 stereo 48 kHz) are delivered through callbacks. The pass-through is supervised every second. State machine idle/init/streaming/error/recovering. Retry every 2 s after a failure or unplug.

## OBS plugin build: options
1. `obs-plugintemplate` as is. It downloads prebuilt obs-deps and Qt (hundreds of MB) and the obs-studio source.
2. Only the obs-studio **libobs headers** for tag 33.0.1 (sparse shallow git clone, a few MB). Link against the installed `/Applications/OBS.app/Contents/Frameworks/libobs.framework`. Minimal CMake, no Qt (the source needs no UI beyond OBS's own properties).
3. No headers: hand-written declarations of the libobs ABI. Fragile, rejected.

## Choice
Option 2 (pending the user's permission for the download). libripsaw and libusb are linked statically, so the bundle has no extra dylibs. Ad-hoc signed.
