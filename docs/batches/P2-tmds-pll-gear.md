# Batch P2: TMDS PLL gear selection after lock (proposed, not approved)

## Problem it addresses
With a games console as source, the card sends a few mis-framed video units per minute: whole lines missing or extra, trailer valid, **trailer byte `c` bit 4 (0x10) set on exactly those units**. It also stalls the stream every few minutes. Measured on two hubs, at 1080p and 720p, with all in-stream polling off. With the Mac as source, there were none in 10 minutes. (`docs/test-report.md`, OBS 30-minute section; raw stream `captures/raw/2026-11-20-193401-console720.raw`, 6 flagged units of 1,778.) `OBSERVED`

## Evidence for this change
- **ADI ADV7604 Register Settings Recommendations Rev 2.5, §1.2.9 "TMDS PLL Gear Selection Optimization":** "For optimum TMDS gear selection, it is required to implement the algorithm shown in Figure 6". The algorithm, on the video-PLL lock interrupt, writes HDMI map reg 0x9D to 0x1 and then to 0x0 (and back to 0x1 when lock is not confirmed). `OBSERVED` (document; figure text partly garbled in extraction)
- **Windows driver:** the input-select path writes HDMI 0x9D := 0x01 (`0x41a64`; our batch P does the same, packet `01 34 01 9D 01`). The interrupt set-up that runs once the signal is up writes **HDMI 0x9D := 0x00** (`0x3e73c`, emulated with the locked-signal snapshot). `OBSERVED`
- **The card:** HDMI 0x9D reads 0x01 (snapshot), i.e. the second step has never been done. `OBSERVED`
- Effect on the stream problem: `GUESSED` until tested. A PLL left in the initial gear could track some sources' clocks (e.g. 59.94 Hz consoles) less well than others.

## Proposed allowlist entry
```
P2: 01 34 01 9D 00     HDMI map (0x68 -> wire 0x34) reg 0x9D := 0x00
```
Used together with the existing `01 34 01 9D 01`:
- once per stream start, when the receiver reports TMDS lock: 0x9D := 0x01, then := 0x00 (ADI's re-select sequence), and
- back to 0x01 on loss of lock (same as the driver's input-select value).
Undo: `01 34 01 9D 01` (already approved).

## Test
Console at 1080p60, `ripsawctl session` for 5 minutes, before and after. Count units with the 0x10 flag, rejected frames and stalls. Also re-check the Mac (protected frame) and the 720p console.
