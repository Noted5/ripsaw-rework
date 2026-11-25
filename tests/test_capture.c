/* Tests for the frame ring and the frame assembler. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "capture.h"

static int failures = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void test_ring_commit_and_pop_in_order(void)
{
    rs_ring *r = rs_ring_create(3, 16);
    CHECK(r != NULL);
    if (!r) return;
    for (uint8_t i = 1; i <= 2; i++) {
        uint8_t *s = rs_ring_begin(r);
        memset(s, i, 16);
        rs_ring_commit(r, 16, i, 100u * i);
    }
    CHECK(rs_ring_count(r) == 2);
    uint8_t buf[16];
    rs_frame_info fi;
    CHECK(rs_ring_pop(r, buf, sizeof buf, &fi, 0) && fi.id == 1 && fi.seq == 0 && fi.t_ns == 100 && buf[0] == 1);
    CHECK(rs_ring_pop(r, buf, sizeof buf, &fi, 0) && fi.id == 2 && fi.seq == 1 && buf[15] == 2);
    CHECK(!rs_ring_pop(r, buf, sizeof buf, &fi, 0));
    rs_ring_destroy(r);
}

static void test_ring_full_drops_oldest_and_counts(void)
{
    rs_ring *r = rs_ring_create(2, 8);
    CHECK(r != NULL);
    if (!r) return;
    for (uint8_t i = 1; i <= 4; i++) {
        uint8_t *s = rs_ring_begin(r);
        s[0] = i;
        rs_ring_commit(r, 8, i, i);
    }
    CHECK(rs_ring_dropped(r) == 2);
    uint8_t buf[8];
    rs_frame_info fi;
    CHECK(rs_ring_pop(r, buf, sizeof buf, &fi, 0) && fi.id == 3 && buf[0] == 3);
    CHECK(rs_ring_pop(r, buf, sizeof buf, &fi, 0) && fi.id == 4);
    rs_ring_destroy(r);
}

static void test_ring_abort_discards_slot(void)
{
    rs_ring *r = rs_ring_create(2, 8);
    CHECK(r != NULL);
    if (!r) return;
    (void)rs_ring_begin(r);
    rs_ring_abort(r);
    CHECK(rs_ring_count(r) == 0);
    uint8_t *s = rs_ring_begin(r);
    s[0] = 9;
    rs_ring_commit(r, 8, 9, 0);
    uint8_t buf[8];
    rs_frame_info fi;
    CHECK(rs_ring_pop(r, buf, sizeof buf, &fi, 0) && fi.id == 9 && fi.seq == 0);
    rs_ring_destroy(r);
}

static void test_ring_pop_refuses_small_buffer(void)
{
    rs_ring *r = rs_ring_create(2, 8);
    CHECK(r != NULL);
    if (!r) return;
    (void)rs_ring_begin(r);
    rs_ring_commit(r, 8, 1, 0);
    uint8_t buf[4];
    rs_frame_info fi;
    CHECK(!rs_ring_pop(r, buf, sizeof buf, &fi, 0));
    rs_ring_destroy(r);
}

/* ---- assembler ---- */
static size_t unit(uint8_t *o, uint8_t id, const uint8_t *pay, size_t pn, int good_trailer)
{
    size_t k = 0;
    o[k++] = 0; o[k++] = 0xff; o[k++] = 0xff; o[k++] = 0xc0;
    o[k++] = id; o[k++] = 1; o[k++] = 0x81; o[k++] = (uint8_t)(id + 1 + 0x81 + 0xc0);
    memcpy(o + k, pay, pn); k += pn;
    o[k++] = 0; o[k++] = 0xff; o[k++] = 0xff; o[k++] = 0xc1;
    o[k++] = id; o[k++] = 2; o[k++] = 4; o[k++] = 0x38;
    o[k++] = (uint8_t)(id + 2 + 4 + 0x38 + 0xc1 + (good_trailer ? 0 : 1));
    o[k++] = 0; o[k++] = 0xff; o[k++] = 0xff; o[k++] = 0x58; o[k++] = 0; o[k++] = 0; o[k++] = 0; o[k++] = 2;
    o[k++] = 0x11; o[k++] = 0x22;
    for (int i = 0; i < 6; i++) { o[k++] = 0xaa; o[k++] = 0x55; }
    return k;
}

static uint64_t fake_now = 1000;
static uint64_t fake_clock(void) { return fake_now += 10; }

static void test_assembler_commits_only_complete_valid_frames(void)
{
    enum { FS = 64 };
    uint8_t pay[FS], s[1024];
    for (int i = 0; i < FS; i++) pay[i] = (uint8_t)(0x20 + i);
    size_t n = 0;
    n += unit(s + n, 1, pay, FS, 1);      /* ok */
    n += unit(s + n, 2, pay, FS - 4, 1);  /* short: incomplete */
    n += unit(s + n, 3, pay, FS, 0);      /* bad trailer checksum */
    n += unit(s + n, 4, pay, FS, 1);      /* ok */
    rs_ring *r = rs_ring_create(4, FS);
    CHECK(r != NULL);
    if (!r) return;
    rs_assembler a;
    rs_asm_init(&a, r, FS, fake_clock);
    for (size_t i = 0; i < n; i += 7) rs_asm_feed(&a, s + i, n - i < 7 ? n - i : 7);
    CHECK(a.st.frames_ok == 2 && a.st.frames_incomplete == 1 && a.st.frames_bad_trailer == 1);
    CHECK(a.st.side_bytes == 8);
    uint8_t buf[FS];
    rs_frame_info fi;
    CHECK(rs_ring_pop(r, buf, sizeof buf, &fi, 0) && fi.id == 1 && memcmp(buf, pay, FS) == 0 && fi.t_ns > 1000);
    CHECK(fi.t_start_ns > 1000 && fi.t_start_ns < fi.t_ns); /* header time, before completion */
    uint64_t first_end = fi.t_ns;
    CHECK(rs_ring_pop(r, buf, sizeof buf, &fi, 0) && fi.id == 4 && fi.seq == 1);
    CHECK(fi.t_start_ns > first_end && fi.t_start_ns < fi.t_ns);
    CHECK(!rs_ring_pop(r, buf, sizeof buf, &fi, 0));
    rs_ring_destroy(r);
}

static void test_assembler_rejects_oversize_payload(void)
{
    enum { FS = 32 };
    uint8_t pay[FS + 10], s[512];
    for (size_t i = 0; i < sizeof pay; i++) pay[i] = 0x30;
    size_t n = unit(s, 7, pay, sizeof pay, 1);
    rs_ring *r = rs_ring_create(2, FS);
    CHECK(r != NULL);
    if (!r) return;
    rs_assembler a;
    rs_asm_init(&a, r, FS, fake_clock);
    rs_asm_feed(&a, s, n);
    CHECK(a.st.frames_oversize == 1 && a.st.frames_ok == 0 && rs_ring_count(r) == 0);
    rs_ring_destroy(r);
}

static void test_classify_fill(void)
{
    const size_t FS = 1920u * 1080u * 2u, LB = 3840u;
    CHECK(rs_classify_fill(FS - 32768u, FS, LB) == RS_REJ_BLOCK16K);
    CHECK(rs_classify_fill(FS - 16384u, FS, LB) == RS_REJ_BLOCK16K);
    CHECK(rs_classify_fill(FS - 3u * LB, FS, LB) == RS_REJ_LINES);
    CHECK(rs_classify_fill(FS - 100u, FS, LB) == RS_REJ_OTHER);
    CHECK(rs_classify_fill(FS + 1u, FS, LB) == RS_REJ_LONG);
    CHECK(rs_classify_fill(FS - 3u * LB, FS, 0) == RS_REJ_OTHER);
}

static void test_assembler_records_rejects_and_bad_run(void)
{
    enum { FS = 64, LB = 8 };
    uint8_t pay[FS + 8], s[2048];
    memset(pay, 0x40, sizeof pay);
    size_t n = 0;
    n += unit(s + n, 1, pay, FS, 1);       /* ok */
    n += unit(s + n, 2, pay, FS - 2 * LB, 1); /* short by 2 lines */
    n += unit(s + n, 3, pay, FS - 3, 1);   /* short by 3 bytes */
    n += unit(s + n, 4, pay, FS + 8, 1);   /* too long */
    rs_ring *r = rs_ring_create(4, FS);
    CHECK(r != NULL);
    if (!r) return;
    rs_assembler a;
    rs_asm_init(&a, r, FS, fake_clock);
    a.line_bytes = LB;
    rs_asm_feed(&a, s, n);
    CHECK(rs_asm_bad_run(&a) == 3);
    CHECK(a.st.rej_lines == 1 && a.st.rej_other == 1 && a.st.rej_long == 1 && a.st.rej_block16k == 0);
    CHECK(a.st.bad_fill_count == 3 && a.st.bad_fills[0] == FS - 2 * LB && a.st.bad_fills[1] == FS - 3 &&
          a.st.bad_fills[2] == FS + 1);
    n = unit(s, 5, pay, FS, 1);            /* a good frame ends the run */
    rs_asm_feed(&a, s, n);
    CHECK(rs_asm_bad_run(&a) == 0 && a.st.frames_ok == 2);
    rs_ring_destroy(r);
}

static void test_monotonic_clock_advances(void)
{
    uint64_t t0 = rs_monotonic_ns(), t1 = rs_monotonic_ns();
    CHECK(t0 > 0 && t1 >= t0);
}

static void test_frame_id_gap_skips_zero_on_wrap(void)
{
    CHECK(rs_frame_id_gap(0x01, 0x02) == 0);
    CHECK(rs_frame_id_gap(0xFF, 0x01) == 0);   /* wrap, 0x00 skipped */
    CHECK(rs_frame_id_gap(0x1D, 0x1F) == 1);
    CHECK(rs_frame_id_gap(0xFE, 0x01) == 1);   /* 0xFF missing */
    CHECK(rs_frame_id_gap(0xFF, 0x02) == 1);   /* 0x01 missing */
    CHECK(rs_frame_id_gap(0x05, 0x05) == 254); /* a full cycle minus one */
}

typedef struct { uint8_t buf[64]; size_t n; } side_rec;
static void side_cb(void *c, const uint8_t *p, size_t n)
{
    side_rec *r = c;
    for (size_t i = 0; i < n && r->n < sizeof r->buf; i++) r->buf[r->n++] = p[i];
}

static void test_assembler_passes_side_data_to_sink(void)
{
    enum { FS = 16 };
    uint8_t pay[FS], s[256];
    for (int i = 0; i < FS; i++) pay[i] = 0x40;
    size_t n = unit(s, 1, pay, FS, 1);
    rs_ring *r = rs_ring_create(2, FS);
    CHECK(r != NULL);
    if (!r) return;
    rs_assembler a;
    rs_asm_init(&a, r, FS, fake_clock);
    side_rec rec = {{0}, 0};
    a.side_cb = side_cb;
    a.side_ctx = &rec;
    rs_asm_feed(&a, s, n);
    CHECK(rec.n == 2 && rec.buf[0] == 0x11 && rec.buf[1] == 0x22);
    rs_ring_destroy(r);
}

static void test_ring_pop_swap_exchanges_buffers(void)
{
    rs_ring *r = rs_ring_create(3, 8);
    CHECK(r != NULL);
    for (uint8_t k = 1; k <= 4; k++) { /* 4 frames into 3 slots: frame 1 dropped */
        uint8_t *w = rs_ring_begin(r);
        memset(w, k, 8);
        rs_ring_commit(r, 8, k, k);
    }
    uint8_t *mine = malloc(8), *orig = mine;
    memset(mine, 0xEE, 8);
    rs_frame_info fi;
    CHECK(rs_ring_pop_swap(r, &mine, &fi, 0) && fi.id == 2 && mine[0] == 2 && mine[7] == 2);
    CHECK(mine != orig); /* got the ring's buffer; the ring now owns ours */
    /* writer reuses our old buffer, never the one we hold */
    uint8_t *w = rs_ring_begin(r);
    memset(w, 9, 8);
    rs_ring_commit(r, 8, 9, 9);
    CHECK(mine[0] == 2);
    CHECK(rs_ring_pop_swap(r, &mine, &fi, 0) && fi.id == 3 && mine[0] == 3);
    CHECK(rs_ring_pop_swap(r, &mine, &fi, 0) && fi.id == 4);
    CHECK(rs_ring_pop_swap(r, &mine, &fi, 0) && fi.id == 9 && mine[0] == 9);
    CHECK(!rs_ring_pop_swap(r, &mine, &fi, 0)); /* empty */
    uint8_t *null_buf = NULL;
    CHECK(!rs_ring_pop_swap(r, &null_buf, &fi, 0));
    free(mine);
    rs_ring_destroy(r); /* frees the buffers it owns, including our original */
}

static void test_rej_window_counts_per_window(void)
{
    rs_rej_window w = {0, 0};
    const uint64_t S = 1000000000ull;
    CHECK(rs_rej_window_count(&w, 5 * S, 100, S) == 0);          /* first call opens the window */
    CHECK(rs_rej_window_count(&w, 5 * S + S / 2, 109, S) == 9);  /* 9 in the window */
    CHECK(rs_rej_window_count(&w, 5 * S + S - 1, 110, S) == 10);
    CHECK(rs_rej_window_count(&w, 6 * S, 112, S) == 0);          /* new window from the current total */
    CHECK(rs_rej_window_count(&w, 6 * S + 1, 113, S) == 1);
    CHECK(rs_rej_window_count(&w, 6 * S + 2, 3, S) == 0);        /* total went back (new stream): restart */
}

static void test_bad_run_peak_survives_a_good_unit(void)
{
    rs_assembler a;
    rs_ring *r = rs_ring_create(2, 4);
    CHECK(r != NULL);
    if (!r) return;
    rs_asm_init(&a, r, 4, NULL);
    /* three short units, then a good one: the run is over, the peak is not */
    static const uint8_t short_u[] = {0x00, 0xFF, 0xFF, 0xC0, 0x01, 0x00, 0x00, 0xC1, 0x11, 0x00, 0xFF, 0xFF, 0xC1,
                                      0x01, 0x00, 0x00, 0x00, 0xC2};
    static const uint8_t good_u[] = {0x00, 0xFF, 0xFF, 0xC0, 0x01, 0x00, 0x00, 0xC1, 0x11, 0x22, 0x33, 0x44, 0x00,
                                     0xFF, 0xFF, 0xC1, 0x01, 0x00, 0x00, 0x00, 0xC2};
    for (int k = 0; k < 3; k++) rs_asm_feed(&a, short_u, sizeof short_u);
    rs_asm_feed(&a, good_u, sizeof good_u);
    CHECK(rs_asm_bad_run(&a) == 0);
    CHECK(rs_asm_rejected(&a) == 3);
    CHECK(rs_asm_take_bad_run_peak(&a) == 3);
    CHECK(rs_asm_take_bad_run_peak(&a) == 0); /* reset by the take */
    rs_ring_destroy(r);
}

int main(void)
{
    test_ring_pop_swap_exchanges_buffers();
    test_assembler_passes_side_data_to_sink();
    test_frame_id_gap_skips_zero_on_wrap();
    test_ring_commit_and_pop_in_order();
    test_ring_full_drops_oldest_and_counts();
    test_ring_abort_discards_slot();
    test_ring_pop_refuses_small_buffer();
    test_assembler_commits_only_complete_valid_frames();
    test_assembler_rejects_oversize_payload();
    test_monotonic_clock_advances();
    test_classify_fill();
    test_assembler_records_rejects_and_bad_run();
    test_rej_window_counts_per_window();
    test_bad_run_peak_survives_a_good_unit();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
