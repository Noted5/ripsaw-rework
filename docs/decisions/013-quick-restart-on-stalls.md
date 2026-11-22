# 013: restart stalls in place, and treat a run of bad units as a stall

## Context
On 2026-11-21/22 the user played for about 2 hours from the OBS preview (nothing on HDMI OUT) and called it "unplayable" after about 30 minutes (OBS log `2026-11-21 22-59-22.txt`).
- Stalls rose with play time: 3 per 10 minutes at first, then 11 and 18, after a clean stretch of about 40 minutes.
- Every USB transfer was a full 64 KiB with 0 timeouts, even during stalls, and the receiver stayed locked ("video: already up").
- Units parsed cleanly (no truncated or bad trailers), but 2,941 complete units were rejected for size. That's 404,648 OK units against 401,707 delivered frames.

So a stall is the card sending whole units of the wrong length until a restart. Each stall cost about 850 ms of frozen picture: 250 ms detection, then a full close, reopen and bring-up check, a 100 ms retry pause and 200 ms of the driver's own settle waits.

## Options
1. Keep the 250 ms timer and the full retry.
2. Detect the run of bad units directly, and restart the stream in place, sending the same approved stop and start packets.
3. Repair bad units on the host. Not possible until we know where the bytes go missing. Logging the sizes (below) is the first step.

## Choice
Option 2, plus diagnostics:
- **3 rejected units in a row** (50 ms at 60p) end the stream. Override with `RS_BAD_RUN=N`; 0 turns it off. The 250 ms no-frame timer stays as a backstop.
- **Quick restart.** After a stall, the stop sequence is sent as before. If the receiver is still locked in the same mode and not encrypted, the stream starts again without closing USB, without the 100 ms retry pause and without the bring-up reads. The packets are the same approved `pre` and `go` steps in the same order as a full retry, including the driver's 2 × 100 ms waits.
- **Rate limit.** More than 4 quick restarts in 10 s falls back to the full retry path.
- **Faster I/O stop.** The USB event loop now waits 20 ms instead of 100 ms.
- **Diagnostics.** Each rejected unit's size is classified as short by whole 16 KiB blocks (the driver's lost-transfer test), short by whole lines, other, or too long. Each stall logs the last 8 sizes. "picture back N ms" measures the freeze. The stats line gains `quick_restarts` and the `rej_*` counts.

## Reason
- This removes the host-side part of the freeze, roughly 850 → 300 ms (`INFERRED`, to be measured), without new device commands.
- The size classes will tell whether the bad units come from the HDMI side (whole lines: dock or cable) or from the card's USB/FPGA path (16 KiB blocks: the driver's own workaround case).
- The rise over play time suggests heat (card or dock), `GUESSED`. That needs the log from the next long session before anything else changes.
