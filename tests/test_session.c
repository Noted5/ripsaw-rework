/* Session tests against a simulated card (no hardware).
 *
 * The fake card answers one-byte I2C reads from a register map, applies one-byte I2C writes,
 * and refuses every OUT packet that is not on the allowlist (like the real transport). Its
 * stream_run produces Ripsaw units (spec §7) for a 640x480 60p input, much faster than real
 * time, with a per-test pattern of good and bad unit sizes. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "test_compat.h"

#include "allowlist.h"
#include "edid.h"
#include "session.h"
#include "transport.h"

static int failures = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define W 640u
#define H 480u
#define FRAME (W * H * 2u)

enum { PAT_GOOD, PAT_ALTERNATE, PAT_BAD_BURST, PAT_PAUSE };

typedef struct {
    pthread_mutex_t mu;
    uint8_t reg[128][256]; /* [7-bit address][register] */
    atomic_int opens, refused, unplug_pending, encrypted, pattern, streams, log_big, edid_reads_left;
    atomic_uint_fast64_t units_sent;
    unsigned burst_at; /* PAT_BAD_BURST / PAT_PAUSE: units before the burst or pause */
    unsigned pause_ms; /* PAT_PAUSE: the first stream sends nothing for this long */
    uint64_t idle_ns;  /* time of the last FPGA 0x05 := 0x00 (idle) */
    uint64_t min_idle_to_work_ns; /* shortest idle -> work mode gap seen (0 = none yet) */
    uint8_t reply;     /* last read result, returned by the next bulk_in */
    int have_reply;
} fake_card;

typedef struct {
    rs_transport base;
    fake_card *card;
    pthread_mutex_t logmu;
    FILE *log; /* written by the stream thread when card->log_big is set */
} fake_tr;

static void card_init(fake_card *c)
{
    memset(c, 0, sizeof *c);
    pthread_mutex_init(&c->mu, NULL);
    /* "video already up" path of rs_bringup, audio already set up, no monitor on HDMI OUT */
    c->reg[0x74][0x02] = 0x71; c->reg[0x74][0x03] = 0xCF; c->reg[0x74][0x06] = 0x00; c->reg[0x74][0x07] = 0x09;
    c->reg[0x32][0x7D] = 0x01; /* repeater: EDID active on port A */
    c->reg[0x20][0x0C] = 0x42; /* receiver powered */
    c->reg[0x10][0x00] = 0x64; /* FPGA version */
    c->reg[0x10][0x07] = 0x0F; /* audio format already set */
    c->reg[0x18][0x03] = 0x91; /* codec already initialised */
    c->reg[0x20][0x6A] = 0xE0; /* receiver locked */
    /* HDMI map (0x68 -> 0x34): 640x480p, htotal 800, vtotal 525 (1050 half-lines), TMDS 25 MHz */
    uint8_t *h = c->reg[0x34];
    h[0x06] = 25; h[0x07] = 0x02; h[0x08] = 0x80; h[0x09] = 0x01; h[0x0A] = 0xE0; h[0x0B] = 0x00;
    h[0x1E] = 0x03; h[0x1F] = 0x20; h[0x26] = 0x04; h[0x27] = 0x1A;
    c->reg[0x22][0xB1] = 0x1C; c->reg[0x22][0xB2] = 0x60; /* CP lines 7264: exact 60 Hz */
}

static uint64_t mono_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void sync_encryption(fake_card *c) { c->reg[0x20][0x6F] = atomic_load(&c->encrypted) ? 0x01 : 0x00; }

static int fake_out(rs_transport *t, uint8_t ep, const uint8_t *d, size_t len, size_t *got, unsigned timeout_ms)
{
    (void)timeout_ms;
    fake_card *c = ((fake_tr *)t)->card;
    const char *id = NULL;
    if (ep != 0x01 || !rs_allowlist_check(ep, d, len, &id)) {
        atomic_fetch_add(&c->refused, 1);
        fprintf(stderr, "fake card: refused packet (%s), len %zu, first byte 0x%02X\n", id ? id : "?", len, len ? d[0] : 0);
        return RS_ERR_REFUSED;
    }
    pthread_mutex_lock(&c->mu);
    sync_encryption(c);
    if (len == 5 && (d[0] == 0x02 || d[0] == 0x04) && d[2] == 1 && d[3] == 1) { /* one-byte read */
        c->reply = c->reg[d[1] & 0x7F][d[4]];
        if (d[1] == 0x3D && d[4] == 0x96) { /* TX: the sink EDID becomes ready after a few reads */
            if (atomic_load(&c->edid_reads_left) > 0) { atomic_fetch_sub(&c->edid_reads_left, 1); c->reply = 0x00; }
            else c->reply = 0x04;
        }
        c->have_reply = 1;
        if (d[1] == 0x20 && d[4] == 0x6F && (c->reply & 1) && atomic_load(&c->unplug_pending) == 1)
            atomic_store(&c->unplug_pending, 2); /* encryption seen: the card goes away now */
    } else if (len == 5 && d[0] == 0x01 && d[2] == 1) { /* one-byte write */
        if (!(d[1] == 0x20 && d[3] == 0x6F)) c->reg[d[1] & 0x7F][d[3]] = d[4];
        if (d[1] == 0x10 && d[3] == 0x05 && d[4] == 0x00) c->idle_ns = mono_ns();
        if (d[1] == 0x10 && d[3] == 0x05 && d[4] == 0x02 && c->idle_ns) { /* the driver waits 100 ms here */
            uint64_t gap = mono_ns() - c->idle_ns;
            if (!c->min_idle_to_work_ns || gap < c->min_idle_to_work_ns) c->min_idle_to_work_ns = gap;
        }
    }
    pthread_mutex_unlock(&c->mu);
    if (got) *got = len;
    return RS_OK;
}

static int fake_in(rs_transport *t, uint8_t ep, uint8_t *buf, size_t cap, size_t *got, unsigned timeout_ms)
{
    (void)ep; (void)timeout_ms;
    fake_card *c = ((fake_tr *)t)->card;
    pthread_mutex_lock(&c->mu);
    int have = c->have_reply;
    if (have && cap) buf[0] = c->reply;
    c->have_reply = 0;
    pthread_mutex_unlock(&c->mu);
    if (!have) return RS_ERR_TIMEOUT;
    if (got) *got = 1;
    return RS_OK;
}

static void fake_close(rs_transport *t)
{
    pthread_mutex_destroy(&((fake_tr *)t)->logmu);
    free(t);
}

static FILE *fake_set_log(rs_transport *t, FILE *f)
{
    fake_tr *ft = (fake_tr *)t;
    pthread_mutex_lock(&ft->logmu);
    FILE *old = ft->log;
    ft->log = f;
    pthread_mutex_unlock(&ft->logmu);
    return old;
}

/* One unit: header, payload of `payload` bytes (never contains 00 FF FF), trailer, side block. */
static size_t make_unit(uint8_t *out, uint8_t id, size_t payload)
{
    size_t k = 0;
    out[k++] = 0x00; out[k++] = 0xFF; out[k++] = 0xFF; out[k++] = 0xC0;
    out[k++] = id; out[k++] = 0x00; out[k++] = 0x00; out[k++] = (uint8_t)(id + 0xC0);
    memset(out + k, 0x80, payload);
    k += payload;
    out[k++] = 0x00; out[k++] = 0xFF; out[k++] = 0xFF; out[k++] = 0xC1;
    out[k++] = id; out[k++] = 0; out[k++] = 0; out[k++] = 0; out[k++] = (uint8_t)(id + 0xC1);
    static const uint8_t side[] = {0x00, 0xFF, 0xFF, 0x58, 0, 0, 0, 8, 1, 0, 2, 0, 3, 0, 4, 0};
    memcpy(out + k, side, sizeof side);
    return k + sizeof side;
}

static int fake_stream_run(rs_transport *t, uint8_t ep, size_t size, unsigned timeout_ms, rs_stream_sink sink, void *ctx,
                           volatile int *stop)
{
    (void)ep; (void)size; (void)timeout_ms;
    fake_card *c = ((fake_tr *)t)->card;
    atomic_fetch_add(&c->streams, 1);
    uint8_t *u = malloc(FRAME + 64);
    if (!u) return RS_ERR_IO;
    uint8_t id = 1;
    unsigned n = 0;
    int first_stream = atomic_load(&c->streams) == 1;
    int ret = RS_OK;
    while (!__atomic_load_n(stop, __ATOMIC_ACQUIRE)) {
        if (atomic_load(&c->unplug_pending) == 2) { ret = RS_ERR_NO_DEVICE; break; }
        int pat = atomic_load(&c->pattern);
        size_t payload = FRAME;
        if (pat == PAT_ALTERNATE && (n & 1)) payload = FRAME - W * 2u; /* every other unit one line short */
        if (pat == PAT_BAD_BURST && n >= c->burst_at && n < c->burst_at + 3) payload = FRAME - W * 2u;
        if (pat == PAT_PAUSE && first_stream && n == c->burst_at) { /* the card goes quiet, USB stays up */
            uint64_t until = mono_ns() + (uint64_t)c->pause_ms * 1000000ull; /* by the clock: sleeps overshoot */
            while (!__atomic_load_n(stop, __ATOMIC_ACQUIRE) && mono_ns() < until) {
                struct timespec ms1 = {0, 1000000L};
                nanosleep(&ms1, NULL);
            }
        }
        size_t len = make_unit(u, id, payload);
        for (size_t off = 0; off < len; off += 65536) sink(ctx, u + off, len - off < 65536 ? len - off : 65536, RS_OK);
        atomic_fetch_add(&c->units_sent, 1);
        if (atomic_load(&c->log_big)) { /* about 1 MB/s of transcript, to reach the rotation size quickly */
            fake_tr *ft = (fake_tr *)t;
            pthread_mutex_lock(&ft->logmu);
            if (ft->log) { for (int k = 0; k < 32; k++) fputs("# fake card: filler line for the rotation test ......\n", ft->log); }
            pthread_mutex_unlock(&ft->logmu);
        }
        id = id == 255 ? 1 : (uint8_t)(id + 1);
        n++;
        struct timespec ts = {0, 2000000L}; /* 500 units/s */
        nanosleep(&ts, NULL);
    }
    if (atomic_load(&c->unplug_pending) == 2) ret = RS_ERR_NO_DEVICE;
    free(u);
    return ret;
}

static rs_transport *fake_open(void *ctx, FILE *log, int *status)
{
    fake_card *c = ctx;
    if (atomic_load(&c->unplug_pending) == 2) { /* replugged */
        atomic_store(&c->unplug_pending, 0);
        atomic_store(&c->encrypted, 0);
    }
    fake_tr *f = calloc(1, sizeof *f);
    if (!f) { *status = RS_ERR_IO; return NULL; }
    f->card = c;
    pthread_mutex_init(&f->logmu, NULL);
    f->log = log;
    f->base.set_log = fake_set_log;
    f->base.bulk_out = fake_out;
    f->base.bulk_in = fake_in;
    f->base.close = fake_close;
    f->base.stream_run = fake_stream_run;
    atomic_fetch_add(&c->opens, 1);
    *status = RS_OK;
    return &f->base;
}

/* ---- host side ---- */
typedef struct {
    atomic_uint_fast64_t video, audio_frames, last_video_ns, max_gap_ns, count_gaps;
    atomic_int last_state, saw_protected, saw_streaming, state_calls, log_lines;
    pthread_mutex_t mu;
    char log[1 << 16];
    size_t log_len;
} host;

static void h_video(void *ctx, const rs_video_frame *f)
{
    (void)f;
    host *h = ctx;
    atomic_fetch_add(&h->video, 1);
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
    uint64_t last = atomic_exchange(&h->last_video_ns, now);
    if (last && atomic_load(&h->count_gaps) && now - last > atomic_load(&h->max_gap_ns)) atomic_store(&h->max_gap_ns, now - last);
}
static void h_audio(void *ctx, const rs_audio_buffer *a) { atomic_fetch_add(&((host *)ctx)->audio_frames, a->frames); }
static void h_state(void *ctx, rs_state st, int status, const char *detail)
{
    (void)status; (void)detail;
    host *h = ctx;
    atomic_fetch_add(&h->state_calls, 1);
    atomic_store(&h->last_state, (int)st);
    if (st == RS_STATE_PROTECTED) atomic_store(&h->saw_protected, 1);
    if (st == RS_STATE_STREAMING) atomic_store(&h->saw_streaming, 1);
}
static void h_log(void *ctx, const char *line)
{
    host *h = ctx;
    atomic_fetch_add(&h->log_lines, 1);
    pthread_mutex_lock(&h->mu);
    size_t n = strlen(line);
    if (h->log_len + n + 2 < sizeof h->log) {
        memcpy(h->log + h->log_len, line, n);
        h->log_len += n;
        h->log[h->log_len++] = '\n';
        h->log[h->log_len] = 0;
    }
    pthread_mutex_unlock(&h->mu);
    if (getenv("RS_TEST_VERBOSE")) fprintf(stderr, "  log: %s\n", line);
}
static int log_has(host *h, const char *s)
{
    pthread_mutex_lock(&h->mu);
    int r = strstr(h->log, s) != NULL;
    pthread_mutex_unlock(&h->mu);
    return r;
}

static void sleep_ms(unsigned ms)
{
    struct timespec ts = {(time_t)(ms / 1000), (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

static char g_edid[1024];
static char g_tr[1024];

static unsigned g_retry_ms = 50;
static int g_tx_watch = 0;
static int g_led = 0;
static int g_rework = 0; /* 1: the built-in "Ripsaw rework" EDID instead of the Razer file */

static rs_session *start(fake_card *c, host *h)
{
    memset(h, 0, sizeof *h);
    pthread_mutex_init(&h->mu, NULL);
    rs_session_config cfg = {g_rework ? NULL : g_edid, g_tr, g_retry_ms, !g_tx_watch, !g_led, fake_open, c, g_rework};
    rs_session_callbacks cb = {h_video, h_audio, h_state, h_log, h};
    rs_session *s = rs_session_create(&cfg, &cb);
    CHECK(s != NULL);
    if (s) CHECK(rs_session_start(s) == RS_OK);
    return s;
}

/* waits up to ms for cond */
#define WAIT_FOR(cond, ms) do { for (unsigned w_ = 0; w_ < (ms) && !(cond); w_ += 10) sleep_ms(10); } while (0)

static void test_good_stream_delivers_frames_and_stops(void)
{
    fake_card c; card_init(&c);
    host h;
    rs_session *s = start(&c, &h);
    if (!s) return;
    WAIT_FOR(atomic_load(&h.video) >= 100, 3000);
    CHECK(atomic_load(&h.video) >= 100);
    CHECK(rs_session_state(s) == RS_STATE_STREAMING);
    CHECK(atomic_load(&h.audio_frames) > 0);
    /* host-thread calls while streaming (TSan build: must be race-free) */
    char info[256];
    for (int i = 0; i < 20; i++) {
        rs_session_set_volume(s, 100 - i, 50 + i);
        rs_session_set_aux_volume(s, i, 100 - i);
        rs_session_set_picture(s, i, 128, 128 + i);
        rs_session_set_activity(s, i & 3);
        rs_session_describe(s, info, sizeof info);
        sleep_ms(20);
    }
    CHECK(strstr(info, "640x480 60p") != NULL);
    rs_session_counters k;
    rs_session_get_counters(s, &k);
    CHECK(k.frames_rejected == 0 && k.quick_restarts == 0);
    CHECK(k.gaps_100ms == 0);
    rs_session_destroy(s);
    CHECK(atomic_load(&h.last_state) == RS_STATE_IDLE);
    CHECK(atomic_load(&c.refused) == 0); /* the session sent only allowlisted packets */
}

static void test_three_bad_units_in_a_row_restart_in_place(void)
{
    fake_card c; card_init(&c);
    atomic_store(&c.pattern, PAT_BAD_BURST);
    c.burst_at = 100;
    host h;
    rs_session *s = start(&c, &h);
    if (!s) return;
    WAIT_FOR(log_has(&h, "quick restart"), 4000);
    CHECK(log_has(&h, "rejected units in a row"));
    CHECK(log_has(&h, "quick restart"));
    CHECK(atomic_load(&c.opens) == 1); /* no USB reopen */
    rs_session_destroy(s);
    CHECK(atomic_load(&c.refused) == 0);
}

static unsigned log_number_after(host *h, const char *s)
{
    pthread_mutex_lock(&h->mu);
    const char *p = strstr(h->log, s);
    unsigned v = p ? (unsigned)strtoul(p + strlen(s), NULL, 10) : 0;
    pthread_mutex_unlock(&h->mu);
    return v;
}

/* The card stops sending for 400 ms: the stall is seen after 150 ms (60p) and the picture is back well
 * under the old 600 ms. The card still sees at least the driver's 100 ms between idle and work mode. */
static void test_pause_restarts_quickly(void)
{
    fake_card c; card_init(&c);
    atomic_store(&c.pattern, PAT_PAUSE);
    c.burst_at = 100;
    c.pause_ms = 400;
    host h;
    rs_session *s = start(&c, &h);
    if (!s) return;
    WAIT_FOR(log_has(&h, "picture back"), 4000);
    CHECK(log_has(&h, "no frames for 150 ms"));
    CHECK(log_has(&h, "quick restart"));
    unsigned back = log_number_after(&h, "picture back ");
    CHECK(back >= 150 && back < 450);
    pthread_mutex_lock(&c.mu);
    uint64_t min_gap = c.min_idle_to_work_ns;
    pthread_mutex_unlock(&c.mu);
    CHECK(min_gap >= 100000000ull);  /* never shorter than the driver's wait */
    CHECK(min_gap < 160000000ull);   /* the I/O thread start-up no longer adds to it */
    CHECK(atomic_load(&c.opens) == 1);
    rs_session_destroy(s);
    CHECK(atomic_load(&c.refused) == 0);
}

/* A 115 ms pause ends on its own: no restart, counted as a pause. */
static void test_short_pause_is_counted_not_restarted(void)
{
    fake_card c; card_init(&c);
    atomic_store(&c.pattern, PAT_PAUSE);
    c.burst_at = 100;
    c.pause_ms = 115;
    host h;
    rs_session *s = start(&c, &h);
    if (!s) return;
    rs_session_counters k;
    for (unsigned w = 0; w < 4000; w += 10) {
        rs_session_get_counters(s, &k);
        if (k.gaps_100ms) break;
        sleep_ms(10);
    }
    sleep_ms(100);
    rs_session_get_counters(s, &k);
    CHECK(k.gaps_100ms == 1);
    if (!(k.gap_max_ms >= 100 && k.gap_max_ms < 150)) fprintf(stderr, "gap_max_ms %llu\n", (unsigned long long)k.gap_max_ms);
    CHECK(k.gap_max_ms >= 100 && k.gap_max_ms < 150);
    CHECK(k.quick_restarts == 0);
    CHECK(!log_has(&h, "no frames for"));
    rs_session_destroy(s);
    CHECK(atomic_load(&c.refused) == 0);
}

static void test_steady_stutter_restarts(void)
{
    fake_card c; card_init(&c);
    atomic_store(&c.pattern, PAT_ALTERNATE); /* never 3 in a row, frames keep coming */
    host h;
    rs_session *s = start(&c, &h);
    if (!s) return;
    WAIT_FOR(log_has(&h, "quick restart"), 4000);
    CHECK(log_has(&h, "rejected units in the last second"));
    CHECK(log_has(&h, "quick restart"));
    rs_session_destroy(s);
    CHECK(atomic_load(&c.refused) == 0);
}

static void test_hdcp_shows_protected_frame_and_resumes(void)
{
    fake_card c; card_init(&c);
    host h;
    rs_session *s = start(&c, &h);
    if (!s) return;
    WAIT_FOR(atomic_load(&h.video) >= 50, 3000);
    atomic_store(&c.encrypted, 1);
    WAIT_FOR(atomic_load(&h.saw_protected), 3000);
    CHECK(atomic_load(&h.saw_protected));
    sleep_ms(300);
    uint64_t audio_while_protected = atomic_load(&h.audio_frames);
    sleep_ms(600);
    CHECK(atomic_load(&h.audio_frames) == audio_while_protected); /* no card audio while protected */
    uint64_t v_prot = atomic_load(&h.video);
    sleep_ms(1100);
    CHECK(atomic_load(&h.video) >= v_prot + 1); /* the generated "protected" frame keeps coming (twice a second) */
    atomic_store(&c.encrypted, 0);
    atomic_store(&h.saw_streaming, 0);
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    WAIT_FOR(atomic_load(&h.saw_streaming), 5000);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    long resume_ms = (long)(t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
    CHECK(resume_ms < 1200); /* protected check every 500 ms, then a 100 ms retry, not the 2 s pause */
    uint64_t v0 = atomic_load(&h.video);
    sleep_ms(300);
    CHECK(atomic_load(&h.video) > v0 + 20);
    rs_session_destroy(s);
    CHECK(atomic_load(&c.refused) == 0);
}

/* HDCP seen and the card unplugged at the same moment: after the replug, picture and sound must flow. */
static void test_hdcp_then_unplug_does_not_leave_picture_off(void)
{
    fake_card c; card_init(&c);
    host h;
    rs_session *s = start(&c, &h);
    if (!s) return;
    WAIT_FOR(atomic_load(&h.video) >= 50, 3000);
    atomic_store(&c.unplug_pending, 1); /* the next encrypted read "unplugs" the card */
    atomic_store(&c.encrypted, 1);
    WAIT_FOR(atomic_load(&c.opens) >= 2, 5000);
    CHECK(atomic_load(&c.opens) >= 2);
    atomic_store(&h.saw_streaming, 0);
    WAIT_FOR(atomic_load(&h.saw_streaming), 5000);
    CHECK(atomic_load(&h.saw_streaming));
    uint64_t v0 = atomic_load(&h.video), a0 = atomic_load(&h.audio_frames);
    sleep_ms(400);
    CHECK(atomic_load(&h.video) > v0 + 20);
    CHECK(atomic_load(&h.audio_frames) > a0);
    rs_session_destroy(s);
    CHECK(atomic_load(&c.refused) == 0);
}

static void test_transcript_rotates_while_streaming(void)
{
    fake_card c; card_init(&c);
    atomic_store(&c.log_big, 1);
    test_setenv("RS_TRANSCRIPT_MAX_MB", "1");
    host h;
    rs_session *s = start(&c, &h);
    if (!s) return;
    WAIT_FOR(log_has(&h, "USB transcript reached"), 6000);
    CHECK(log_has(&h, "USB transcript reached 1 MB"));
    uint64_t v0 = atomic_load(&h.video);
    sleep_ms(300);
    CHECK(atomic_load(&h.video) > v0 + 20); /* streaming went on */
    rs_session_destroy(s);
    test_unsetenv("RS_TRANSCRIPT_MAX_MB");
    char part[1100];
    for (unsigned n = 1; n <= 5; n++) {
        snprintf(part, sizeof part, "%.*s.%u.txt", (int)(strlen(g_tr) - 4), g_tr, n);
        if (n == 1) CHECK(access(part, F_OK) == 0);
        if (n == 5) CHECK(access(part, F_OK) != 0); /* at most 4 parts */
        unlink(part);
    }
    CHECK(access(g_tr, F_OK) == 0); /* the current file */
}

/* A monitor appears on HDMI OUT while streaming: the transmitter re-init and HDMI-audio step run in
 * small pieces, so the picture keeps coming (the blocking path paused ~100 ms per EDID check). */
static void test_monitor_hotplug_does_not_freeze_the_picture(void)
{
    fake_card c; card_init(&c);
    uint8_t *tx = c.reg[0x3D], *cea = c.reg[0x3F];
    tx[0xF5] = 0x75; tx[0xF6] = 0x11;
    tx[0x41] = 0x50; tx[0x42] = 0x00; /* powered down, no monitor yet */
    cea[0x80] = 0x02; cea[0x82] = 0x20;               /* CEA extension, DTDs at 0x20 */
    cea[0x84] = 0x65; cea[0x85] = 0x03; cea[0x86] = 0x0C; cea[0x87] = 0x00; cea[0x88] = 0x10; cea[0x89] = 0x00; /* HDMI VSDB */
    atomic_store(&c.edid_reads_left, 6);
    host h;
    g_tx_watch = 1;
    rs_session *s = start(&c, &h);
    g_tx_watch = 0;
    if (!s) return;
    WAIT_FOR(atomic_load(&h.video) >= 100, 3000);
    atomic_store(&h.count_gaps, 1);
    pthread_mutex_lock(&c.mu);
    tx[0x42] = 0x50; /* monitor plugged in: HPD */
    pthread_mutex_unlock(&c.mu);
    WAIT_FOR(log_has(&h, "pass-through: HDMI mode + audio"), 5000);
    CHECK(log_has(&h, "pass-through re-init after monitor hot-plug: OK"));
    CHECK(log_has(&h, "pass-through: HDMI mode + audio"));
    pthread_mutex_lock(&c.mu);
    CHECK(tx[0xAF] == 0x06 && tx[0x44] == 0x69); /* T5 sent */
    pthread_mutex_unlock(&c.mu);
    CHECK(atomic_load(&h.max_gap_ns) < 150000000ull); /* no freeze while the monitor was set up */
    rs_session_counters k;
    rs_session_get_counters(s, &k);
    CHECK(k.tx_reinits == 1);
    rs_session_destroy(s);
    CHECK(atomic_load(&c.refused) == 0);
}

/* LED when the host quits: steady red by default (driver's power-on look), off with the option. */
static void test_led_on_quit(int off_option)
{
    fake_card c; card_init(&c);
    host h;
    g_led = 1;
    rs_session *s = start(&c, &h);
    g_led = 0;
    if (!s) return;
    rs_session_set_led_off_on_stop(s, off_option);
    WAIT_FOR(atomic_load(&h.video) >= 50, 3000);
    pthread_mutex_lock(&c.mu);
    CHECK(c.reg[0x10][0x87] == 0x03 && c.reg[0x10][0x89] == 0x03); /* PWM init while capturing */
    pthread_mutex_unlock(&c.mu);
    rs_session_destroy(s);
    pthread_mutex_lock(&c.mu);
    if (off_option) CHECK(c.reg[0x10][0x80] == 0xF1 && c.reg[0x10][0x81] == 0x00); /* preset "off" */
    else CHECK(c.reg[0x10][0x80] == 0x11 && c.reg[0x10][0x81] == 0x64);           /* preset "c1": red */
    pthread_mutex_unlock(&c.mu);
    CHECK(atomic_load(&c.refused) == 0);
}

/* Brightness slider (batch L3): presets go out scaled; a change while capturing applies within 100 ms. */
/* Console off: the session waits between retries with the card closed. Quitting then must still
 * turn the LED off (2026-11-25: it stayed on the waiting pattern). */
static void test_led_off_on_quit_without_signal(void)
{
    fake_card c; card_init(&c);
    c.reg[0x20][0x6A] = 0x00; /* receiver not locked */
    host h;
    g_led = 1;
    g_retry_ms = 2000;
    rs_session *s = start(&c, &h);
    g_led = 0;
    g_retry_ms = 50;
    if (!s) return;
    rs_session_set_led_off_on_stop(s, 1);
    WAIT_FOR(log_has(&h, "not ready to stream"), 3000);
    sleep_ms(200); /* now in the 2 s pause, card closed */
    pthread_mutex_lock(&c.mu);
    CHECK(c.reg[0x10][0x81] != 0x00); /* waiting pattern shown, not off */
    pthread_mutex_unlock(&c.mu);
    int opens = atomic_load(&c.opens);
    rs_session_destroy(s);
    pthread_mutex_lock(&c.mu);
    CHECK(c.reg[0x10][0x80] == 0xF1 && c.reg[0x10][0x81] == 0x00); /* preset "off" */
    pthread_mutex_unlock(&c.mu);
    CHECK(atomic_load(&c.opens) == opens + 1); /* opened once more for the LED */
    CHECK(atomic_load(&c.refused) == 0);
}

static void test_led_brightness(void)
{
    fake_card c; card_init(&c);
    host h;
    g_led = 1;
    rs_session *s = start(&c, &h);
    g_led = 0;
    if (!s) return;
    rs_session_set_led_brightness(s, 50);
    WAIT_FOR(atomic_load(&h.video) >= 50, 3000);
    sleep_ms(300);
    pthread_mutex_lock(&c.mu);
    CHECK(c.reg[0x10][0x80] == 0x31 && c.reg[0x10][0x81] == 0x32); /* 480p: both channels (yellow) at 50 % */
    pthread_mutex_unlock(&c.mu);
    rs_session_set_led_brightness(s, 20);
    sleep_ms(300);
    pthread_mutex_lock(&c.mu);
    CHECK(c.reg[0x10][0x81] == 0x14);
    pthread_mutex_unlock(&c.mu);
    rs_session_destroy(s);
    CHECK(atomic_load(&c.refused) == 0);
}


/* EDID choice: the session reports which EDID the card holds, and a different choice waits for a
 * replug (batch E runs only on a cold card). */
static void test_edid_reported(int preload_rework)
{
    fake_card c; card_init(&c);
    if (preload_rework) rs_edid_rework_build(c.reg[0x36]);
    int saved = g_rework;
    g_rework = 1;
    host h;
    rs_session *s = start(&c, &h);
    g_rework = saved;
    if (!s) return;
    WAIT_FOR(atomic_load(&h.video) >= 10, 3000);
    if (preload_rework) {
        CHECK(log_has(&h, "EDID on the card: Ripsaw rework"));
        CHECK(!log_has(&h, "after the card is replugged"));
        CHECK(rs_session_edid_active(s) == RS_EDID_REWORK);
    } else {
        CHECK(log_has(&h, "EDID on the card: unknown; Ripsaw rework applies after the card is replugged"));
        rs_session_stop(s); /* force retries: each bring-up checks again, the line must not repeat */
        rs_session_start(s);
        WAIT_FOR(atomic_load(&h.video) >= 20, 3000);
        pthread_mutex_lock(&h.mu);
        int lines = 0;
        for (const char *p = h.log; (p = strstr(p, "applies after the card is replugged")) != NULL; p++) lines++;
        pthread_mutex_unlock(&h.mu);
        CHECK(lines == 1);
        CHECK(rs_session_edid_active(s) == RS_EDID_UNKNOWN);
    }
    CHECK(rs_session_set_edid(s, 1) == RS_OK);
    CHECK(rs_session_set_edid(s, 0) == RS_ERR_STATE); /* no Razer file in this session */
    rs_session_destroy(s);
    CHECK(atomic_load(&c.refused) == 0);
}

/* No signal for a long time (console off): after a few loud attempts the session keeps retrying
 * but logs once, not every attempt (26-27 Nov: 28,543 attempts, 7 lines each). The picture comes
 * back as soon as the signal does, and the attempts are logged again. */
static void test_no_signal_wait_is_quiet(void)
{
    fake_card c; card_init(&c);
    c.reg[0x20][0x6A] = 0x00; /* receiver not locked */
    host h;
    rs_session *s = start(&c, &h);
    if (!s) return;
    WAIT_FOR(atomic_load(&c.opens) >= 4, 3000);
    int logs0 = atomic_load(&h.log_lines), states0 = atomic_load(&h.state_calls), opens0 = atomic_load(&c.opens);
    WAIT_FOR(atomic_load(&c.opens) >= opens0 + 10, 5000);
    int attempts = atomic_load(&c.opens) - opens0;
    CHECK(attempts >= 10);                                   /* still retrying */
    CHECK(atomic_load(&h.log_lines) - logs0 <= 2);           /* but not logging each attempt */
    CHECK(atomic_load(&h.state_calls) - states0 <= 2);
    CHECK(log_has(&h, "retrying quietly"));
    CHECK(rs_session_input(s, NULL, 0) == RS_INPUT_NO_SIGNAL); /* the status screen still knows */
    pthread_mutex_lock(&c.mu);
    c.reg[0x20][0x6A] = 0xF1; /* console on */
    pthread_mutex_unlock(&c.mu);
    WAIT_FOR(atomic_load(&h.saw_streaming), 3000);
    CHECK(atomic_load(&h.saw_streaming));
    CHECK(log_has(&h, "quiet wait ended"));
    rs_session_destroy(s);
    CHECK(atomic_load(&c.refused) == 0);
}

int main(void)
{
    test_fine_timer();
    const char *src = getenv("RS_SOURCE_DIR");
    snprintf(g_edid, sizeof g_edid, "%s/re/extracted/edid_0x56e00.bin", src ? src : RS_SOURCE_DIR);
    if (access(g_edid, R_OK) != 0) {
        printf("note: Razer EDID file not found (%s): running every test with the Ripsaw rework EDID\n", g_edid);
        g_rework = 1;
    }
    snprintf(g_tr, sizeof g_tr, "%s/libripsaw-test-session-%d.txt", test_tmp(), (int)getpid());
    unlink(g_tr);
    test_good_stream_delivers_frames_and_stops();
    test_three_bad_units_in_a_row_restart_in_place();
    test_steady_stutter_restarts();
    test_pause_restarts_quickly();
    test_short_pause_is_counted_not_restarted();
    g_retry_ms = 2000; /* the real pause: resuming after HDCP must not wait for it */
    test_hdcp_shows_protected_frame_and_resumes();
    g_retry_ms = 50;
    test_hdcp_then_unplug_does_not_leave_picture_off();
    test_transcript_rotates_while_streaming();
    test_monitor_hotplug_does_not_freeze_the_picture();
    test_led_on_quit(0);
    test_led_on_quit(1);
    test_led_off_on_quit_without_signal();
    test_led_brightness();
    test_no_signal_wait_is_quiet();
    test_edid_reported(1);
    test_edid_reported(0);
    unlink(g_tr);
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
