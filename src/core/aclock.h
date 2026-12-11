/* Audio timestamps for the host (OBS): card audio plus generated silence over stalls.
 *
 * OBS adds audio buffering (a permanent delay, never removed while OBS runs) whenever a source hands it
 * audio stamped earlier than the window it is mixing. So the rules here are:
 *   - timestamps never go backwards (no sample before the end of the previous one);
 *   - no sample is stamped more than RS_AC_LATE_MAX_NS before "now": older leading samples are dropped;
 *   - during a stall, silence keeps the stream continuous, but only for RS_AC_FILL_MAX_NS after the last
 *     real audio. After that the source simply stops, which OBS ignores.
 * OBS ignores small corrections (libobs/obs-source.c, OBS 33): a timestamp within 70 ms of where the
 * source's previous audio ended is replaced by that end, so the audio is appended back to back. So
 * end_ns tracks where OBS really is, and a correction is either none (back to back) or a jump of at
 * least RS_AC_JUMP_NS, which OBS does apply (2026-11-29: small jumps were swallowed, OBS fell behind
 * by up to 109 ms in a burst of stalls and added buffering).
 * Pure logic, no OBS calls: the caller passes the time and does the output. */
#ifndef RS_ACLOCK_H
#define RS_ACLOCK_H

#include <stdint.h>

#define RS_AC_RATE 48000u
#define RS_AC_LATE_MAX_NS 40000000ull    /* oldest timestamp allowed: now - 40 ms */
#define RS_AC_SHIFT_MAX_NS 100000000ull  /* real audio up to 100 ms before the end is moved up to it */
#define RS_AC_FILL_AFTER_NS 20000000ull  /* start filling when audio is 20 ms overdue (was 40 until 2026-12-11:
                                            a fill starting at 40 was already late, so it jumped) */
#define RS_AC_FILL_MAX_NS 3000000000ull  /* fill at most 3 s after the last real audio */
#define RS_AC_FILL_CHUNK 4800u           /* silence per call, at most (100 ms) */
#define RS_AC_OBS_SMOOTH_NS 70000000ull  /* OBS TS_SMOOTHING_THRESHOLD: smaller jumps are ignored */
#define RS_AC_JUMP_NS 75000000ull        /* smallest jump we make: OBS applies it */
#define RS_AC_LAND_NS 10000000ull        /* first audio and jumps land no earlier than now - 10 ms */

typedef struct {
    uint64_t end_ns;      /* just after the last sample handed out, 0 = none */
    uint64_t real_end_ns; /* just after the last real (card) sample handed out, 0 = none */
    int last_was_fill;
    uint64_t trimmed, shifts, silence, late_skips; /* counters for the log */
} rs_aclock;

void rs_aclock_reset(rs_aclock *c);

/* Real audio: `frames` samples that finished arriving at `now`. Returns how many samples to emit
 * (0 = drop the whole buffer); *skip = leading samples to drop, *ts = timestamp of the first kept one. */
uint32_t rs_aclock_place(rs_aclock *c, uint64_t now, uint32_t frames, uint64_t *ts, uint32_t *skip);

/* Silence: call once per video tick, repeatedly until it returns 0. Returns how many silent samples
 * to emit at *ts. */
uint32_t rs_aclock_fill(rs_aclock *c, uint64_t now, uint64_t *ts);

#endif
