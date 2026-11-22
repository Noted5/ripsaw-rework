# 016: Shorter freeze per stall (2026-11-23)

## Context
In the 1 h 42 min session of 2026-11-22 there were 22 stalls. The quick restart recovered every one, and the picture froze for 595–660 ms each time. The user says it is playable but still noticeable.

The USB transcript of the first stall (`transcript-2026-11-22-223318.1.txt`, 22:34:22) shows where the time went. `OBSERVED`:

| Step | ms |
|---|---|
| last good frame → stall detected (250 ms threshold) | 256 |
| stop sequence, quick-restart checks | 52 |
| format writes, flush, **driver's 100 ms wait**, idle | 103 |
| **driver's 100 ms wait** + I/O thread start + **our extra 50 ms** | 160 |
| work mode → first frame | 39 |

The two 100 ms waits come from the driver's own restart routine (`docs/batches/R-restart.md`, `OBSERVED` in the disassembly). The 50 ms and the serial thread start are ours.

## Options
1. Shorten the driver's 100 ms waits. Rejected: the card's tolerance for this is `GUESSED`, and it would change the approved sequence's timing.
2. Start the I/O thread during the driver's second wait, and drop the extra 50 ms. The card sees the same packets in the same order, and the idle → work-mode gap goes from about 160 ms back to the driver's 100 ms (a test checks it is never shorter).
3. Lower the no-frame threshold from 250 ms to 150 ms (9 frame times at 60p). At low frame rates the threshold is at least 5 frame times. No new traffic; a false alarm costs one quick restart, which uses approved packets.

## Choice
2 and 3. Also new: the counters `gaps_100ms` and `gap_max_ms` count pauses of 100 ms or more that ended without a restart. They appear in the OBS stats line. If they show many pauses just under 150 ms, the threshold is too tight; if they show none, it could go lower.

## Expected result
About 617 − 106 − 55 ≈ 455 ms per stall on the card. `INFERRED`, to be measured. The simulated card measures 357 ms (its I/O is instant).
