#include "aclock.h"

#include <string.h>

static uint64_t frames_to_ns(uint64_t n) { return n * 1000000000ull / RS_AC_RATE; }
static uint64_t ns_to_frames_up(uint64_t ns) { return (ns * RS_AC_RATE + 999999999ull) / 1000000000ull; }

void rs_aclock_reset(rs_aclock *c) { memset(c, 0, sizeof *c); }

/* Where a sample stamped `want` really lands in OBS (see aclock.h). */
static uint64_t obs_lands(const rs_aclock *c, uint64_t want)
{
    if (!c->end_ns) return want;
    uint64_t d = want > c->end_ns ? want - c->end_ns : c->end_ns - want;
    return d < RS_AC_OBS_SMOOTH_NS ? c->end_ns : want;
}

uint32_t rs_aclock_place(rs_aclock *c, uint64_t now, uint32_t frames, uint64_t *ts, uint32_t *skip)
{
    *skip = 0;
    *ts = 0;
    if (frames == 0) return 0;
    uint64_t dur = frames_to_ns(frames);
    uint64_t target = now > dur ? now - dur : 0; /* where these samples belong in real time */
    uint64_t floor = now > RS_AC_LATE_MAX_NS ? now - RS_AC_LATE_MAX_NS : 0;
    uint64_t start, drop = 0;
    if (c->end_ns && c->end_ns >= floor) {
        /* OBS is on time: continue back to back */
        start = c->end_ns;
        if (target < start) {
            uint64_t over = start - target;
            if (c->last_was_fill || over > RS_AC_SHIFT_MAX_NS) drop = ns_to_frames_up(over); /* stay on real time */
            else c->shifts++; /* arrival jitter: keep the samples back to back */
        } else if (target - start >= RS_AC_OBS_SMOOTH_NS) {
            start = target; /* a real gap: OBS applies a jump this big */
        }
    } else {
        /* first audio, or OBS would be behind "now - 40 ms": jump to real time, by enough for OBS to apply it */
        uint64_t land = now > RS_AC_LAND_NS ? now - RS_AC_LAND_NS : 0;
        start = target > land ? target : land;
        if (!c->end_ns && start > target) {
            /* first audio: start at now - 10 ms and keep the newest samples, up to 30 ms worth (a block of
             * 16.7 ms stays whole and ends slightly ahead of now; an old backlog is dropped) */
            uint64_t keep_max = ns_to_frames_up(RS_AC_LAND_NS + 20000000ull);
            if (frames > keep_max) {
                drop = frames - keep_max;
                c->late_skips += drop;
            }
            start = land;
            target = start; /* nothing more to drop */
        }
        if (c->end_ns && start < c->end_ns + RS_AC_JUMP_NS) start = c->end_ns + RS_AC_JUMP_NS;
        if (start > target) {
            uint64_t extra = ns_to_frames_up(start - target);
            drop = extra;
            c->late_skips += extra;
        }
    }
    if (drop >= frames) {
        c->trimmed += frames;
        return 0;
    }
    uint32_t keep = frames - (uint32_t)drop;
    c->trimmed += drop;
    *skip = (uint32_t)drop;
    *ts = start;
    c->end_ns = obs_lands(c, start) + frames_to_ns(keep);
    c->real_end_ns = c->end_ns;
    c->last_was_fill = 0;
    return keep;
}

uint32_t rs_aclock_fill(rs_aclock *c, uint64_t now, uint64_t *ts)
{
    *ts = 0;
    if (!c->end_ns || !c->real_end_ns) return 0;
    if (now <= c->end_ns + RS_AC_FILL_AFTER_NS && c->last_was_fill == 0) return 0;
    if (now > c->real_end_ns && now - c->real_end_ns > RS_AC_FILL_MAX_NS) { /* signal gone: stop */
        c->end_ns = 0;
        c->real_end_ns = 0;
        c->last_was_fill = 0;
        return 0;
    }
    uint64_t upto = now - RS_AC_FILL_AFTER_NS / 2; /* stay a little behind real time */
    uint64_t floor = now - RS_AC_LATE_MAX_NS;
    uint64_t start = c->end_ns;
    if (start < floor) { /* the tick came late: jump ahead (by enough for OBS) instead of stamping in the past */
        uint64_t land = now - RS_AC_LAND_NS;
        start = c->end_ns + RS_AC_JUMP_NS > land ? c->end_ns + RS_AC_JUMP_NS : land;
        if (start + 1000000ull >= upto) { /* the jump lands ahead of real time: a 1 ms chunk there sets it */
            *ts = start;
            uint32_t n1 = RS_AC_RATE / 1000u;
            c->end_ns = start + frames_to_ns(n1);
            c->silence += n1;
            c->last_was_fill = 1;
            return n1;
        }
    }
    if (start + 1000000ull >= upto) return 0;
    uint64_t n = (upto - start) * RS_AC_RATE / 1000000000ull;
    if (n > RS_AC_FILL_CHUNK) n = RS_AC_FILL_CHUNK;
    if (n == 0) return 0;
    *ts = start;
    c->end_ns = start + frames_to_ns(n);
    c->silence += n;
    c->last_was_fill = 1;
    return (uint32_t)n;
}
