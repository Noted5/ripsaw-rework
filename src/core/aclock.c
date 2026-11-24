#include "aclock.h"

#include <string.h>

static uint64_t frames_to_ns(uint64_t n) { return n * 1000000000ull / RS_AC_RATE; }
static uint64_t ns_to_frames_up(uint64_t ns) { return (ns * RS_AC_RATE + 999999999ull) / 1000000000ull; }

void rs_aclock_reset(rs_aclock *c) { memset(c, 0, sizeof *c); }

uint32_t rs_aclock_place(rs_aclock *c, uint64_t now, uint32_t frames, uint64_t *ts, uint32_t *skip)
{
    *skip = 0;
    *ts = 0;
    if (frames == 0) return 0;
    uint64_t dur = frames_to_ns(frames);
    uint64_t start = now > dur ? now - dur : 0;
    uint64_t drop = 0;
    if (c->end_ns && start < c->end_ns) {
        uint64_t over = c->end_ns - start;
        if (c->last_was_fill || over > RS_AC_SHIFT_MAX_NS) {
            drop = ns_to_frames_up(over); /* after silence, or far behind: drop the overlap, stay on real time */
        } else {
            c->shifts++; /* arrival jitter: keep the samples back to back */
        }
        start = c->end_ns;
    }
    uint64_t floor = now > RS_AC_LATE_MAX_NS ? now - RS_AC_LATE_MAX_NS : 0;
    if (start < floor) { /* would be stamped too far in the past: drop the oldest samples */
        uint64_t extra = ns_to_frames_up(floor - start);
        drop += extra;
        start += frames_to_ns(extra);
        c->late_skips += extra;
    }
    if (drop >= frames) {
        c->trimmed += frames;
        return 0;
    }
    uint32_t keep = frames - (uint32_t)drop;
    c->trimmed += drop;
    *skip = (uint32_t)drop;
    *ts = start;
    c->end_ns = start + frames_to_ns(keep);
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
    if (c->end_ns < floor) c->end_ns = floor; /* the tick came late: skip ahead instead of stamping in the past */
    if (c->end_ns + 1000000ull >= upto) return 0;
    uint64_t n = (upto - c->end_ns) * RS_AC_RATE / 1000000000ull;
    if (n > RS_AC_FILL_CHUNK) n = RS_AC_FILL_CHUNK;
    if (n == 0) return 0;
    *ts = c->end_ns;
    c->end_ns += frames_to_ns(n);
    c->silence += n;
    c->last_was_fill = 1;
    return (uint32_t)n;
}
