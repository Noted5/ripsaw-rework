# 017: 64 stream transfers in flight instead of 32 (2026-11-24)

## Context
On 2026-11-24 the damaged-frame rate was high from the start of play: 13 and then 23 rejected units per minute right after a cold replug, compared with about 3 per minute on 2026-11-22. Almost all rejects are "lines": whole lines missing from a unit. USB itself reports no errors and no ring drops. The card is behind a USB 3.1 hub (a dock) that also carries the Mac's internet connection (AX88179A Ethernet, en10). The user has no adapter to plug the card into the Mac directly.

`INFERRED`: missing lines with clean USB look like the card's own buffer overflowing whenever the host leaves the endpoint without a queued read for too long. With 32 × 64 KiB queued there is about 8 ms of slack at 249 MB/s, and a hub that also carries network traffic can add delays of that size.

## Options
1. Keep 32.
2. 64 × 64 KiB: 4 MiB, about 16 ms of slack. Tested in decision 006: a 60 s run with 0 frames lost and 0 timeouts. The transfer size stays at 64 KiB, the size the driver uses. Larger transfers are known to break the stream.
3. More than 64: not tested.

## Choice
2. No new packets: only more of the same bulk IN reads queued at once. `RS_INFLIGHT` still overrides it for experiments.

## How to judge
Compare rejected units per minute and freezes per 10 minutes in the next session with 2026-11-24 18:22–18:44 (2–12 per minute) on the same hub. If nothing changes, the cause is not host latency. Then power or the card itself is more likely, and this can go back to 32.
