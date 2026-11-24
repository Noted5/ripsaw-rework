/* Audio timestamp rules (src/core/aclock.c): never backwards, never older than now - 40 ms,
 * silence over stalls but only for 3 s after the last real audio. */
#include <stdio.h>
#include <stdlib.h>

#include "aclock.h"

static int failures = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define MS 1000000ull
#define T0 (1000ull * 1000 * MS) /* any start time well above 0 */

/* what OBS would be handed, checked against the rules */
typedef struct {
    uint64_t end;      /* end of the last emitted sample */
    unsigned backward; /* samples stamped before the previous end (beyond 1 sample of rounding) */
    unsigned late;     /* emissions stamped before now - 40 ms */
    uint64_t real, fill;
} sink;

static void emit(sink *k, uint64_t now, uint64_t ts, uint32_t n, int is_fill)
{
    if (k->end && ts + 30000 < k->end) k->backward++; /* 30 us: below one sample */
    if (ts + RS_AC_LATE_MAX_NS < now) k->late++;
    k->end = ts + (uint64_t)n * 1000000000ull / RS_AC_RATE;
    if (is_fill) k->fill += n; else k->real += n;
}

static void real(rs_aclock *c, sink *k, uint64_t now, uint32_t frames)
{
    uint64_t ts;
    uint32_t skip;
    uint32_t n = rs_aclock_place(c, now, frames, &ts, &skip);
    if (n) emit(k, now, ts, n, 0);
    CHECK(n + skip == frames || n == 0);
}

static void tick(rs_aclock *c, sink *k, uint64_t now)
{
    uint64_t ts;
    uint32_t n;
    while ((n = rs_aclock_fill(c, now, &ts)) != 0) emit(k, now, ts, n, 1);
}

static void test_steady_audio_untouched(void)
{
    rs_aclock c; rs_aclock_reset(&c);
    sink k = {0};
    uint64_t now = T0;
    for (int i = 0; i < 600; i++) { /* 10 s of 800-sample buffers at 60 per second */
        now += 16666667ull;
        real(&c, &k, now, 800);
        tick(&c, &k, now + 2 * MS);
    }
    CHECK(k.backward == 0 && k.late == 0);
    CHECK(k.real == 600u * 800u); /* nothing dropped */
    CHECK(k.fill == 0);
}

static void test_stall_fills_then_stops_after_3s(void)
{
    rs_aclock c; rs_aclock_reset(&c);
    sink k = {0};
    uint64_t now = T0;
    for (int i = 0; i < 60; i++) { now += 16666667ull; real(&c, &k, now, 800); }
    uint64_t last_real = now;
    for (int i = 0; i < 600; i++) { now += 16666667ull; tick(&c, &k, now); } /* 10 s, no card audio */
    CHECK(k.backward == 0 && k.late == 0);
    /* silence covers about 3 s after the last real audio, then nothing (the old code filled forever) */
    CHECK(k.fill > 2900u * 48u && k.fill < 3000u * 48u);
    uint64_t before = k.fill;
    for (int i = 0; i < 60; i++) { now += 16666667ull; tick(&c, &k, now); }
    CHECK(k.fill == before);
    CHECK(now - last_real > 10000 * MS);
    /* audio comes back: starts fresh at real time */
    now += 16666667ull;
    real(&c, &k, now, 800);
    CHECK(k.real == 61u * 800u);
    CHECK(k.late == 0);
}

static void test_resume_after_short_stall_trims_overlap(void)
{
    rs_aclock c; rs_aclock_reset(&c);
    sink k = {0};
    uint64_t now = T0;
    for (int i = 0; i < 60; i++) { now += 16666667ull; real(&c, &k, now, 800); }
    for (int i = 0; i < 28; i++) { now += 16666667ull; tick(&c, &k, now); } /* about 470 ms */
    /* the card delivers a 100 ms chunk at once: overlaps the silence already handed out */
    now += 5 * MS;
    real(&c, &k, now, 4800);
    CHECK(k.backward == 0 && k.late == 0);
    CHECK(c.trimmed > 0);
    CHECK(k.real < 60u * 800u + 4800u);
}

static void test_big_late_burst_is_not_stamped_in_the_past(void)
{
    rs_aclock c; rs_aclock_reset(&c);
    sink k = {0};
    uint64_t now = T0;
    for (int i = 0; i < 60; i++) { now += 16666667ull; real(&c, &k, now, 800); }
    now += 520 * MS;
    real(&c, &k, now, 24000); /* 500 ms of audio arriving at once, no fill in between */
    CHECK(k.backward == 0);
    CHECK(k.late == 0); /* the old code handed this out stamped 500 ms in the past */
    CHECK(c.late_skips > 0);
}

static void test_backward_jump_beyond_shift_is_trimmed(void)
{
    rs_aclock c; rs_aclock_reset(&c);
    sink k = {0};
    uint64_t now = T0;
    for (int i = 0; i < 10; i++) { now += 16666667ull; real(&c, &k, now, 800); }
    /* a chunk whose start lies 150 ms before the current end (beyond the 100 ms shift range) */
    uint64_t ts, s;
    uint32_t skip;
    (void)s;
    uint64_t end = c.end_ns;
    uint32_t n = rs_aclock_place(&c, end - 10 * MS, 7680, &ts, &skip); /* 160 ms chunk ending 10 ms before end */
    CHECK(n == 0 || ts >= end); /* never before the end (the old code emitted it 150 ms back) */
}

static void test_late_tick_skips_ahead(void)
{
    rs_aclock c; rs_aclock_reset(&c);
    sink k = {0};
    uint64_t now = T0;
    for (int i = 0; i < 60; i++) { now += 16666667ull; real(&c, &k, now, 800); }
    now += 300 * MS; /* the graphics thread was busy for 300 ms: the first fill comes late */
    tick(&c, &k, now);
    CHECK(k.late == 0 && k.backward == 0); /* the old code filled from 300 ms ago */
    CHECK(k.fill > 0);
}

static void test_random_jitter_keeps_the_rules(void)
{
    rs_aclock c; rs_aclock_reset(&c);
    sink k = {0};
    uint64_t now = T0;
    srand(1234);
    for (int i = 0; i < 20000; i++) {
        now += (uint64_t)(rand() % 40) * MS / 2; /* 0-20 ms steps */
        int r = rand() % 100;
        if (r < 70) real(&c, &k, now, (uint32_t)(200 + rand() % 2000));
        else if (r < 72) now += (uint64_t)(rand() % 800) * MS; /* stalls and hiccups */
        tick(&c, &k, now);
    }
    CHECK(k.backward == 0);
    CHECK(k.late == 0);
    CHECK(k.real > 0 && k.fill > 0);
}

int main(void)
{
    test_steady_audio_untouched();
    test_stall_fills_then_stops_after_3s();
    test_resume_after_short_stall_trims_overlap();
    test_big_late_burst_is_not_stamped_in_the_past();
    test_backward_jump_beyond_shift_is_trimmed();
    test_late_tick_skips_ahead();
    test_random_jitter_keeps_the_rules();
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
