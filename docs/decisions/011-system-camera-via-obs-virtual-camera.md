# 011: System-wide camera through OBS Virtual Camera (Phase 5)

## Context
Phase 5 wants the card to appear as a camera in QuickTime Player, Safari, Zoom and Photo Booth. Apple's route for a third-party camera is a CoreMediaIO Camera Extension. A Camera Extension is a system extension.

Constraints:
- The user has no paid Apple Developer Program membership.
- SIP stays on.
- This Mac has 0 code-signing identities (`security find-identity -v -p codesigning`).

## Evidence (`OBSERVED`, 2026-11-20)
- Apple's "Supported capabilities (macOS)" table (developer.apple.com/help/account/reference/supported-capabilities-macos) marks **System Extension** for ADP and Developer ID only, not for the free "Apple Developer" membership.
- Loading an unsigned or development-signed system extension needs `systemextensionsctl developer on`. Apple's forums report that this command refuses to run while SIP is on.
- OBS 33.0.1 ships its own Camera Extension, signed by the OBS Project (team `2MMRE5MTB8`): `com.obsproject.obs-studio.mac-camera-extension`. On this Mac, `systemextensionsctl list` shows it as `[activated waiting for user]`.

## Options
1. Our own Camera Extension. Blocked: needs a paid membership or SIP off.
2. Pay for the Apple Developer Program, then build our own extension. Costs money and is the user's call.
3. **OBS Virtual Camera fed by the obs-ripsaw source.** Needs no signing on our side and keeps SIP on. The user approves OBS's extension once in System Settings.
4. Stop Phase 5.

## Choice
Option 3, chosen by the user on 2026-11-20.

## Consequences
- OBS must be running and the Virtual Camera started. Apps see a camera named "OBS Virtual Camera", not "Razer Ripsaw".
- Video only. HDMI audio stays in OBS; a CoreAudio device (AudioServerPlugIn) remains an optional, separate step.
- HDCP rule still holds. Protected input reaches the virtual camera only as the protected-content frame.
- The system change is the user's own approval of a third-party (OBS) extension in System Settings. It is logged in `docs/system-changes.md`. Undo it in System Settings → General → Login Items & Extensions → Camera Extensions, or by uninstalling OBS.
