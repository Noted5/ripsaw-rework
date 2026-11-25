# 021: Our own EDID, "Ripsaw rework" (2026-11-25)

## Context
Until now the card got the "Razer Ripsaw" EDID from the Windows driver. That has three problems:
1. The package can't be shared or published, because it contains Razer data.
2. It offers 1080i, 480i and 576i, which the plugin rejects. A console can pick one of them and get the "Unsupported video mode" screen.
3. It has no video capability block, so the source can't signal its quantization range. That is a likely cause of colour range mistakes (INFERRED).

The user wants a Windows and Linux port later, and asked for an EDID of our own named "Ripsaw reworked". The name field holds 13 characters, so it is "Ripsaw rework". The user chose that name, and maker code RSW or NTD.

## Options
1. Keep the Razer EDID.
2. Edit the Razer EDID. It would still be derived from Razer data.
3. **Build our own from the public EDID / CEA-861 layouts (chosen).**

## Choice
- `src/core/edid.c` builds the image from spec §3.1.
  - The SHA-256 is pinned in `src/core/edid.h`, and batch E writes only pinned images.
  - Maker code RSW. Neither RSW nor NTD is in the UEFI PNP registry (2,557 entries, downloaded 2026-11-25). RSW reads as "Ripsaw".
  - Content: only what the card captures (up to 1080p60, progressive, 8-bit). The quantization range is selectable, and the "Game" content type is flagged.
  - Left out: HDR, deep colour, 4:2:0, VRR/ALLM (HDMI Forum block) and interlaced modes.
- The HDMI physical address is kept at byte 0x9F. The approved E-SPA write stays exactly the same, so the only allowlist change is a second pinned image. The user approved this on 2026-11-25.
- The plugin has an "EDID" choice: Razer original or Ripsaw rework.
  - The default stays Razer until the user has tested ours on the Mac and the console.
  - If the plugin has no Razer file, it uses ours.
  - A change applies at the next replug, because batch E runs only on a cold card. The session logs which EDID the card holds.
- The session tests now run without the Razer file, using our EDID instead of skipping.

## Check
- `test_edid`: 54 checks, including:
  - header and checksums;
  - maker and name;
  - both timings at most 150 MHz and progressive;
  - every VIC maps to FPGA codes;
  - no deep colour, HDR, 4:2:0 or HDMI Forum block;
  - VCDB QS/QY set;
  - physical address at 0x9F;
  - every batch E packet passes the allowlist;
  - the hash matches the pin.
- `test_session`: 103 checks. They include the EDID report for a card holding our EDID, and for one holding another EDID (which logs "applies after the card is replugged"). They pass with and without the Razer file.
- On the card: not yet. Next is the user's test (Mac shows "Ripsaw rework", console picks 1080p60, colour range, 720p30).

## Not done
- Making "Ripsaw rework" the default, and leaving the Razer EDID out of the installer. That waits for the card test.
