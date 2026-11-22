# 014: Code-review fixes: stutter restart, transcript rotation, simulated-card tests

Date: 2026-11-22. Approved by the user ("Fix top four").

## Context
The code review found four problems. Steady stutter never caused a restart. Transcripts grew without limit: 119 MB in one 9.5 h OBS session, 207 MB in the folder. An HDCP detection together with an unplug could leave picture and audio switched off. And the session logic (stalls, restarts, HDCP) had no tests or ThreadSanitizer build.

## Choices
1. **Reject-rate restart.** Besides 3 rejected units in a row, the stream also restarts when 10 or more units are rejected within a 1 s window (`RS_BAD_RATE`, 0 = off). The size of the window and the threshold are an engineering choice, not a protocol fact. Background rate in the long session of 2026-11-21: at most a few dozen rejects per stream, over minutes (OBS log `rejected` counts), so 10 in one second does not fire in normal play. At 60p, alternating good/bad units give 30 per second. The run check now uses the **peak** run since the last check (`rs_asm_take_bad_run_peak`), because a run can end between two 20 ms checks. The test with a fast simulated card showed that. Whether a restart cures intermittent bad units is `INFERRED` from the solid-stall case.
2. **Transcript rotation.** At 20 MB (`RS_TRANSCRIPT_MAX_MB`, 0 = never), the file becomes `<name>.1.txt` and the older parts shift up, keeping at most 4. A fresh file then continues, so every transfer is still logged and one OBS session keeps at most about 100 MB. The USB transport switches files under a mutex (`set_log`), because the stream thread writes notes too. At load, the OBS plugin deletes `transcript-*.txt` files in `~/Library/Logs/obs-ripsaw/` that are older than 14 days. Evidence transcripts in `captures/` are not affected.
   Rejected options:
   - Rotating only between attempts: a single stream can run for hours, so that wouldn't cap the size.
   - Logging less: the project rule says log every transfer.
3. **Protected flag** is cleared at the start of every attempt.
4. **Simulated card** (`tests/test_session.c`, test only). It answers I²C reads from a register map, refuses any packet not on the allowlist, and streams 640×480 units at 500 per second in good, burst or alternating patterns. A transcript-replay stream was rejected because the session's polling order depends on timing. The tests skip when the local EDID image is missing. `-DRS_TSAN=ON` builds everything with ThreadSanitizer. It found races on the stop and protected flags, which are now accessed atomically.

## Not changed
No new USB packets; the allowlist is unchanged.
