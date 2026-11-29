# 022: Audio corrections OBS actually applies; quiet waiting without a signal (2026-11-29)

## Context
The 25–27 Nov play sessions (STATUS, 2026-11-29) showed two problems.
1. **Audio delay.** On 25 Nov at 21:25, three stalls within 6 s made OBS add 64 ms of audio buffering for the Ripsaw (106 ms in total for the rest of the session).
   - Why (from `libobs/obs-source.c`, OBS 33.0.1, `source_output_audio_data`): when a source's new audio timestamp is within `TS_SMOOTHING_THRESHOLD` (70 ms) of where its previous audio ended, OBS replaces the timestamp with that end. It appends the audio back to back.
   - Our aclock (decision 018) corrected lateness with small forward jumps: skipping late samples, and the fill's skip-ahead after a late tick. OBS silently ignored those jumps, so its real position fell behind until the mix window passed it, and OBS added buffering.
   - The aclock tests didn't model this. With OBS's rule added to the test sink, the old code let OBS fall up to **109 ms** behind in a burst test, and 87 ms behind with a 0.02 % slow card clock.
2. **Noisy waiting.** With no signal, the session retried every ~2.3 s and logged 7 lines each time. Over 18.5 h that was 28,543 attempts, a 14.6 MB OBS log and ~100 MB of USB transcripts.

## Choice
- **aclock:**
  - `end_ns` now tracks where OBS really is (`obs_lands`).
  - A correction is either none (back to back, while OBS is no more than 40 ms behind) or a jump of at least 75 ms (`RS_AC_JUMP_NS`), which OBS applies. A jump may land up to about 35 ms ahead of real time; later audio then trims the overlap as before.
  - A long stall's fill now starts with such a jump. The jump falls inside the stall's silence.
- **Session:**
  - After the same failure 3 times in a row, attempts continue quietly. Their log lines and repeated init/error/recovering callbacks are dropped.
  - One line says so, a summary follows every 10 min, and the next change is logged ("quiet wait ended after N attempts").
  - After 5 min of quiet waiting the retry pace is 2.5 times slower (5 s), so the USB transcript (still written for every transfer, as required) grows more slowly.
  - The status screen still sees the input state.

## Check
- **test_aclock:** 54,403 checks, 0 failures. The OBS rule is modelled in the sink, and two new tests were added:
  - a burst of stalls: OBS is never more than 40 ms behind and never more than 80 ms ahead;
  - a slow card clock, 10 min.
- **test_session:** 114 checks, including the new quiet-wait test (≥10 attempts, ≤2 log lines, ≤2 state callbacks, picture back once the signal returns). Passes in the ASan/UBSan and TSan builds.
- **Not yet checked in a real session:** the OBS log should show no "adding … audio buffering (source: Razer Ripsaw)" lines.
