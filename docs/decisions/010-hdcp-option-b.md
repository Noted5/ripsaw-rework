# 010: HDCP on the Mac link, and option (b) "stop offering HDCP" (open)

## Context
macOS HDCP-encrypts its output to the Ripsaw on every connect (`docs/test-report.md`, HDCP section). With the project rule enforced (`src/core/protect.c`), the Mac desktop therefore shows only the "PROTECTED CONTENT" frame. The user asked to explore option (b): make the card stop offering HDCP to the source, so a source sends ordinary content unencrypted and refuses protected content, as an HDCP-less capture device does. No decryption would be involved.

## What is known (2026-11-20)
- The receiver loads its HDCP keys itself: HDMI 0x04 bit 5 "HDCP keys read" = 1, bit 4 "error" = 0 (live 0xAB; meaning per Linux adv7604 log_status). `OBSERVED`
- BCAPS (repeater map 0x40) reads 0x80. `OBSERVED`
- **Neither the Windows driver nor the Linux adv7604/adv7842 drivers contain any code that disables HDCP**, changes BCAPS/BKSV, or stops the part answering HDCP on the DDC bus (Linux: repeater-map accesses are EDID/SPA only; driver: repeater writes in the emulated bring-up are EDID/SPA only). `OBSERVED` (Linux: fetched source, partly model-summarised; driver: decompile/emulation)
- So there is **no observed or documented control** to base option (b) on. Any register choice now would be `GUESSED`, would touch the HDCP block itself, and is not allowed by the project rules ("a GUESSED fact is never implemented"; "never ... work around HDCP").

## Options
1. Keep the rule enforced; the Mac is not a capture source on this setup (current behaviour).
2. Pursue (b) only from ADI's own documentation: the ADV7604 hardware user guide / register map. If it documents a supported way to stop the HDCP receiver from answering (so the source sees a non-HDCP sink), propose that exact register change as a reviewed batch, and the user decides whether it fits the rule.
3. Use an HDMI source that does not apply HDCP (consoles' non-protected content, many cameras/PCs).

## Status
Open. Nothing written to the card. Waiting for the user: provide the ADV7604 register documentation for option 2, or stay with option 1.

## Update 2026-11-20: ADI documentation reviewed
The user supplied the **ADV7604 Hardware Manual (Rev. F, Aug 2010)** and the **ADV7604 Register Settings Recommendations (Rev. 2.5, Jun 2010)**. They are kept in the project folder and git-ignored (third-party). Text extracted and searched for every HDCP, BCAPS, KSV and DDC control:
- §7.14: the HDCP engine decrypts automatically once a transmitter authenticates over the DDC bus. Keys come from an on-chip OTP ROM (`HDCP_KEYS_READ` / `HDCP_KEY_ERROR`, HDMI 0x04 [5]/[4]). `IO 0x6F[0] HDMI_ENCRPT_RAW` = "content encrypted, HDCP decryption in use" (confirms our detection bit).
- BCAPS (repeater 0x40) only selects HDCP features (bit 7 HDMI vs DVI receiver, bit 0 fast re-auth, bit 5 repeater). It is not an on/off switch.
- The only control that changes how the receiver answers HDCP on the DDC bus is **`HDCP_A0` (HDMI 0x02 [3])**: 0 = HDCP port at 0x74, 1 = 0x76, "set to 1 only for a second receiver dual-link configuration". Moving the port off the standard address would make a source believe the sink has no HDCP. That is using a documented bit against its stated purpose to change HDCP behaviour, i.e. a workaround.
- **No documented "disable HDCP" control exists** in either document. The Recommendations document's HDCP content is BCAPS bit 7 and a repeater-map register (0x77) workaround, nothing that turns HDCP off.

## Decision
**Option (b) is closed** under the project rule ("never attempt to strip, bypass or work around HDCP"). The rule stays enforced (option 1): HDCP-encrypted input shows the protected-content frame. Sources without HDCP capture normally. Changing this would mean changing the project rule itself, which is the user's call and should be written in CLAUDE.md first.
