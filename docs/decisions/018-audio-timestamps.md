# 018: Audio timestamp rules in a tested module (2026-11-24)

## Context
In the session of 2026-11-24 19:11–23:39, OBS raised the Ripsaw's audio buffering four times: 21 → 149 → 298 → 960 ms ("Max audio buffering reached!"). OBS never lowers it while it runs, so the sound ended about 1 s late. OBS adds buffering when a source hands it audio stamped earlier than the window it is mixing (`libobs/obs-audio.c`, `add_audio_buffering` when `min_ts < ts.start`).

Two plugin bugs did that. Both are `OBSERVED` in the log or in the code:
1. **The silence fill never stopped.** The 3 s limit was measured from the end of the last audio handed out, and the fill itself kept moving that point. During 48 minutes without signal (20:54–21:42) the silence counter grew by 138.6 M samples, which is 48 minutes at 48 kHz. Each graphics-thread hiccup during that time stamped silence too far in the past. The +149 ms at 21:05 came with no signal at all.
2. **Late audio went out unclamped.** A card buffer that started more than 100 ms before the previous end was handed out at its own (old) time. So was a fill after a long video tick. Both happen around restarts: +128 ms at 20:18:38 during a stall, and the same at 18:44:53 earlier.

## Choice
A pure module, `src/core/aclock.c`, with tests (`tests/test_aclock.c`, 14,877 checks; run against the old behaviour, 9 of its checks fail):
- timestamps never go backwards;
- nothing is stamped earlier than now − 40 ms; older leading samples are dropped;
- silence is filled only for 3 s after the last **real** audio. After that the source stops, which OBS ignores (`audio_pending`).
The plugin only passes in the time and outputs the result. A new log counter, `audio_late_skips`, counts samples dropped for being late.

## Cost
After a stall, up to a few tens of ms of card audio may be dropped instead of being delayed. That's inaudible next to the freeze itself, and it beats a growing delay.
