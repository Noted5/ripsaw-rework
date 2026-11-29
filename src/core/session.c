/* libripsaw session (see session.h). */
#include "session.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef __APPLE__
#include <IOKit/pwr_mgt/IOPMLib.h>
#endif

#include "batch.h"
#include "bringup.h"
#include "edid.h"
#include "capture.h"
#include "led.h"
#include "mode.h"
#include "protect.h"
#include "ripsaw.h"
#include "transport.h"
#include "transcript.h"
#include "tx.h"
#include "usb.h"


/* Flags shared between the host, worker and I/O threads: always accessed atomically. */
#define FLAG_GET(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define FLAG_SET(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELEASE)
/* Counters: written by the worker and I/O threads, read by the host. */
#define CNT_ADD(f, n) __atomic_fetch_add(&s->cnt.f, (uint64_t)(n), __ATOMIC_RELAXED)
#define CNT_SET(f, v) __atomic_store_n(&s->cnt.f, (uint64_t)(v), __ATOMIC_RELAXED)
#define CNT_GET(f) __atomic_load_n(&s->cnt.f, __ATOMIC_RELAXED)

struct rs_session {
    rs_session_config cfg;
    char edid_path[1024], transcript_path[1024];
    rs_session_callbacks cb;
    uint8_t edid[256];         /* image for the next bring-up (guarded by mu) */
    uint8_t edid_razer[256];   /* the Razer file, if loaded */
    int have_razer;
    int edid_active;           /* rs_edid_kind found on the card at the last bring-up */
    int edid_logged_want;      /* worker: the choice the last EDID log line was about (-1 = none) */

    pthread_mutex_t mu;
    pthread_t worker;
    int worker_running;
    volatile int stop_req; /* set by rs_session_stop */
    volatile int io_stop;  /* stream_run stop flag */
    rs_state state;
    rs_session_counters cnt;

    /* per-attempt */
    rs_transport *t;
    FILE *log;
    rs_ring *ring;
    rs_assembler a;
    int io_status;
    rs_mode mode;
    size_t frame_bytes;
    volatile int protected_flag; /* set as soon as encryption is seen: drop audio */
    int retry_soon;              /* worker thread: the next attempt should follow after 100 ms (HDCP ended) */
    /* quiet waiting (2026-11-29): after the same failure 3 times in a row (console off), attempts go on
     * but their log lines and repeated init/error/recovering callbacks are dropped; a summary follows every
     * 10 min, and the next change (picture back, other failure) is logged. */
    volatile int quiet;
    int quiet_r;
    unsigned quiet_attempts;
    uint64_t quiet_since_ns, quiet_next_ns;
    uint8_t audio_tail[4];
    size_t audio_tail_n;
    volatile int activity; /* RS_ACT_* from the host */
    volatile int led_off;  /* host option: LED dark instead of the status scheme */
    volatile int tx_off;   /* host option: no pass-through supervision */
    volatile int led_dark_on_stop; /* host option: LED off (instead of steady red) when the session stops */
    volatile int led_level;        /* host option: LED brightness 0..100 % (batch L3) */
    int led_cur_level;             /* level the current preset was written with */
    volatile int pic_b, pic_c, pic_s; /* picture adjustment requested by the host (S1) */
    volatile unsigned pic_gen;        /* bumped on every change */
    unsigned pic_applied;             /* pic_gen applied in this attempt; pic_gen + 1 = none yet */
    volatile int vol_cap, vol_pt;     /* console volume requested by the host (V2), percent */
    volatile int aux_cap, aux_pt;     /* 3.5 mm input volume requested by the host (V1), percent */
    volatile unsigned vol_gen;
    unsigned vol_applied;
    rs_input input;        /* guarded by mu */
    int usb_speed;         /* libusb speed of the last open, 0 unknown */
    uint64_t stream_start_ns; /* start of the current session's first stream, for per-minute rates */
    int16_t pcm[16384];    /* audio conversion buffer (worker thread) */
    char input_detail[64]; /* guarded by mu */
    int led_cur;           /* preset applied in this attempt, -1 = none yet (card may have been replugged) */
    uint64_t rej_base, ring_drop_base; /* rejected units and ring drops of earlier streams (session totals) */
    uint64_t gap_from_ns;  /* last good frame before a stall, 0 = none pending (for "picture back" log) */
    struct { unsigned width, height, fps; int ntsc, usb_speed; uint64_t start_ns; } desc; /* for rs_session_describe; guarded by mu */
};

const char *rs_state_name(rs_state s)
{
    switch (s) {
    case RS_STATE_IDLE: return "idle";
    case RS_STATE_INIT: return "init";
    case RS_STATE_STREAMING: return "streaming";
    case RS_STATE_ERROR: return "error";
    case RS_STATE_RECOVERING: return "recovering";
    case RS_STATE_PROTECTED: return "protected";
    }
    return "?";
}

static void vslog(rs_session *s, const char *fmt, va_list ap)
{
    char line[256];
    vsnprintf(line, sizeof line, fmt, ap);
    s->cb.on_log(s->cb.ctx, line);
}

/* logs even while waiting quietly */
static void slog_always(rs_session *s, const char *fmt, ...)
{
    if (!s->cb.on_log) return;
    va_list ap;
    va_start(ap, fmt);
    vslog(s, fmt, ap);
    va_end(ap);
}

static void slog(rs_session *s, const char *fmt, ...)
{
    if (!s->cb.on_log || FLAG_GET(s->quiet)) return;
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    s->cb.on_log(s->cb.ctx, line);
}

static void bu_log(void *ctx, const char *line) { slog((rs_session *)ctx, "bring-up: %s", line); }

static void set_input(rs_session *s, rs_input in, const char *detail)
{
    pthread_mutex_lock(&s->mu);
    s->input = in;
    snprintf(s->input_detail, sizeof s->input_detail, "%s", detail ? detail : "");
    pthread_mutex_unlock(&s->mu);
}

static void set_state(rs_session *s, rs_state st, int status, const char *detail)
{
    pthread_mutex_lock(&s->mu);
    s->state = st;
    pthread_mutex_unlock(&s->mu);
    if (FLAG_GET(s->quiet)) {
        if (st == RS_STATE_INIT || st == RS_STATE_ERROR || st == RS_STATE_RECOVERING) return; /* the repeating cycle */
        FLAG_SET(s->quiet, 0);
        slog_always(s, "quiet wait ended after %u attempts", s->quiet_attempts);
    }
    if (s->cb.on_state) s->cb.on_state(s->cb.ctx, st, status, detail);
}

static void msleep_interruptible(rs_session *s, unsigned ms)
{
    for (unsigned k = 0; k < ms && !FLAG_GET(s->stop_req); k += 50) {
        struct timespec ts = {0, 50 * 1000000L};
        nanosleep(&ts, NULL);
    }
}

/* Card LED (batch L2): apply the scheme's preset when it changes. Needs the device open. */
static void led_update(rs_session *s, rs_led_state st)
{
    if (s->cfg.no_led || !s->t) return;
    rs_led_preset want = FLAG_GET(s->led_off) ? RS_LED_OFF : rs_led_choose(st, s->mode.height, FLAG_GET(s->activity));
    if (st == RS_LEDSTATE_STOPPED && FLAG_GET(s->led_dark_on_stop)) want = RS_LED_OFF;
    int level = FLAG_GET(s->led_level);
    if ((int)want == s->led_cur && level == s->led_cur_level) return;
    int r = RS_OK;
    if (s->led_cur < 0) r = rs_led_init(s->t);
    if (r == RS_OK) r = rs_led_apply_level(s->t, want, (unsigned)level);
    if (r == RS_OK) { s->led_cur = (int)want; s->led_cur_level = level; }
    else slog(s, "LED %s: %s", rs_led_name(want), rs_status_name(r));
}

/* Card picture adjustment (batch S1): write when changed; a fresh attempt re-applies non-neutral values. */
static void pic_update(rs_session *s)
{
    if (!s->t) return;
    unsigned gen = FLAG_GET(s->pic_gen);
    if (gen == s->pic_applied) return;
    int b = FLAG_GET(s->pic_b), c = FLAG_GET(s->pic_c), sat = FLAG_GET(s->pic_s);
    int r = rs_rx_cp_adjust(s->t, b, c, sat);
    if (r == RS_OK) {
        s->pic_applied = gen;
        slog(s, "picture: brightness %d contrast %d saturation %d (%s)", b, c, sat,
             (b || c != 128 || sat != 128) ? "on" : "off");
    } else {
        slog(s, "picture adjust: %s", rs_status_name(r));
        s->pic_applied = gen; /* do not retry every 100 ms; the next change or attempt tries again */
    }
}

/* Volume (batch V1): write when changed; a fresh attempt re-applies non-default values. */
static void vol_update(rs_session *s)
{
    if (!s->t) return;
    unsigned gen = FLAG_GET(s->vol_gen);
    if (gen == s->vol_applied) return;
    int c = FLAG_GET(s->vol_cap), p = FLAG_GET(s->vol_pt), ac = FLAG_GET(s->aux_cap), ap = FLAG_GET(s->aux_pt);
    int r = rs_mixer_set_volume(s->t, c, p);
    if (r == RS_OK) r = rs_mixer_set_aux_volume(s->t, ac, ap);
    s->vol_applied = gen;
    if (r == RS_OK)
        slog(s, "volume: console capture %d%% (0x%02X), console HDMI OUT %d%% (0x%02X), aux capture %d%% (0x%02X), aux HDMI OUT %d%% (0x%02X)",
             c, rs_volume_code(c), p, rs_volume_code(p), ac, rs_volume_code(ac), ap, rs_volume_code(ap));
    else slog(s, "volume: %s", rs_status_name(r));
}

/* ---- audio: side-block bytes -> interleaved int16 stereo ---- */
static void side_cb(void *ctx, const uint8_t *p, size_t n)
{
    rs_session *s = ctx;
    if (!s->cb.on_audio || n == 0 || FLAG_GET(s->protected_flag)) return;
    int16_t *pcm = s->pcm;
    size_t frames = 0;
    while (n > 0) {
        size_t take = 4 - s->audio_tail_n;
        if (take > n) take = n;
        memcpy(s->audio_tail + s->audio_tail_n, p, take);
        s->audio_tail_n += take;
        p += take;
        n -= take;
        if (s->audio_tail_n == 4) {
            pcm[2 * frames] = (int16_t)(s->audio_tail[0] | (s->audio_tail[1] << 8));
            pcm[2 * frames + 1] = (int16_t)(s->audio_tail[2] | (s->audio_tail[3] << 8));
            s->audio_tail_n = 0;
            if (++frames == sizeof s->pcm / sizeof s->pcm[0] / 2) {
                rs_audio_buffer ab = {pcm, frames, 48000, 2, rs_monotonic_ns()};
                s->cb.on_audio(s->cb.ctx, &ab);
                CNT_ADD(audio_frames, frames);
                frames = 0;
            }
        }
    }
    if (frames) {
        rs_audio_buffer ab = {pcm, frames, 48000, 2, rs_monotonic_ns()};
        s->cb.on_audio(s->cb.ctx, &ab);
        CNT_ADD(audio_frames, frames);
    }
}

static FILE *g_raw; /* debug: RS_RAW_FILE dumps the raw EP 0x83 stream (reads only) */

static void io_sink(void *ctx, const uint8_t *data, size_t len, int status)
{
    rs_session *s = ctx;
    if (g_raw && len) fwrite(data, 1, len, g_raw);
    if (status == RS_OK) CNT_ADD(usb_ok, 1);
    else if (status == RS_ERR_TIMEOUT) CNT_ADD(usb_timeouts, 1);
    else CNT_ADD(usb_errors, 1);
    if (len) rs_asm_feed(&s->a, data, len);
}

static void *io_thread(void *ctx)
{
    rs_session *s = ctx;
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    s->io_status = s->t->stream_run(s->t, 0x83, 65536, 1000, io_sink, s, &s->io_stop);
    FLAG_SET(s->io_stop, 1);
    return NULL;
}

/* USB transcript size limit (2026-11-22): a 9.5 h OBS session wrote 119 MB. Past the limit the file
 * becomes part .1 (older parts shift up, at most RS_TR_KEEP kept) and a fresh file continues.
 * Every transfer is still logged. RS_TRANSCRIPT_MAX_MB overrides the size (0 = never rotate). */
#define RS_TR_MAX_MB 20u
#define RS_TR_KEEP 4u

static uint64_t transcript_cap(void)
{
    const char *ev = getenv("RS_TRANSCRIPT_MAX_MB");
    return (ev ? strtoull(ev, NULL, 10) : RS_TR_MAX_MB) * 1024ull * 1024ull;
}

/* Before an attempt opens the file. */
static void transcript_rotate_closed(rs_session *s)
{
    uint64_t cap = transcript_cap();
    struct stat st;
    if (cap && stat(s->transcript_path, &st) == 0 && (uint64_t)st.st_size >= cap) rs_tr_rotate(s->transcript_path, RS_TR_KEEP);
}

/* While the card is open (worker thread): switch the transport to a fresh file. */
static void transcript_rotate_open(rs_session *s)
{
    uint64_t cap = transcript_cap();
    if (!cap || !s->log || !s->t || !s->t->set_log) return;
    off_t pos = ftello(s->log);
    if (pos < 0 || (uint64_t)pos < cap) return;
    if (rs_tr_rotate(s->transcript_path, RS_TR_KEEP) != 0) return; /* the open file is now part 1 */
    FILE *nf = fopen(s->transcript_path, "a");
    if (!nf) return;
    FILE *old = s->t->set_log(s->t, nf);
    s->log = nf;
    if (old) fclose(old);
    slog(s, "USB transcript reached %llu MB: older part renamed, continuing in a fresh file", (unsigned long long)(cap >> 20));
}

static void close_attempt(rs_session *s)
{
    if (s->t) { s->t->close(s->t); s->t = NULL; }
    if (s->log) { fclose(s->log); s->log = NULL; }
    if (s->ring) { rs_ring_destroy(s->ring); s->ring = NULL; }
}

/* HDCP-encrypted input: deliver only the generated frame (twice a second) until the encryption
 * ends or a stop is requested. Never streams from the card meanwhile. */
static int protected_wait(rs_session *s, unsigned w, unsigned h)
{
    FLAG_SET(s->protected_flag, 1);
    CNT_ADD(protected_events, 1);
    set_input(s, RS_INPUT_PROTECTED, NULL);
    set_state(s, RS_STATE_PROTECTED, RS_OK, "HDCP-encrypted input: not captured");
    slog(s, "input is HDCP-encrypted: showing the protected-content frame");
    if (w == 0 || h == 0) { w = 1920; h = 1080; }
    size_t n = (size_t)w * h * 2u;
    uint8_t *f = malloc(n);
    if (!f) return RS_ERR_ARG;
    rs_make_protected_frame(f, w, h);
    int enc = 1, r = RS_OK;
    while (!FLAG_GET(s->stop_req) && enc) {
        led_update(s, RS_LEDSTATE_PROTECTED);
        if (s->cb.on_video) { uint64_t now_ns = rs_monotonic_ns();
            rs_video_frame vf = {f, n, w, h, now_ns, 0, now_ns}; s->cb.on_video(s->cb.ctx, &vf); }
        msleep_interruptible(s, 500);
        if ((r = rs_rx_read_hdcp(s->t, &enc)) != RS_OK) break;
    }
    free(f);
    FLAG_SET(s->protected_flag, 0);
    if (!enc) { slog(s, "HDCP encryption ended: resuming"); s->retry_soon = 1; }
    return r == RS_OK ? RS_ERR_STATE : r;
}

enum { RS_OUT_STOP, RS_OUT_STALL, RS_OUT_MODE, RS_OUT_PROTECTED, RS_OUT_IO };
#define RS_BAD_RUN_MAX 3                           /* rejected units in a row that count as a stall (50 ms at 60p) */
#define RS_BAD_RATE_MAX 10                         /* rejected units within RS_BAD_RATE_WINDOW_NS that count as stutter */
#define RS_BAD_RATE_WINDOW_NS 1000000000ull
#define RS_STALL_MS_DEFAULT 150u                   /* no complete frame for this long = stall (see stream_once) */
#define RS_QUICK_MAX 4                             /* quick restarts allowed per window */
#define RS_QUICK_WINDOW_NS (10ull * 1000000000ull)

static const char *rej_kind_name(size_t fill, size_t frame, size_t line)
{
    switch (rs_classify_fill(fill, frame, line)) {
    case RS_REJ_BLOCK16K: return "16K";
    case RS_REJ_LINES: return "lines";
    case RS_REJ_LONG: return "long";
    default: return "other";
    }
}

/* Logs the sizes of the last rejected units (after the I/O thread has ended). */
static void log_rejects(rs_session *s, const char *why)
{
    const rs_asm_stats *st = &s->a.st;
    unsigned n = st->bad_fill_count < RS_BAD_FILLS ? st->bad_fill_count : RS_BAD_FILLS;
    char list[160] = "";
    size_t k = 0;
    for (unsigned i = 0; i < n && k < sizeof list; i++) {
        size_t f = st->bad_fills[(st->bad_fill_count - n + i) % RS_BAD_FILLS];
        long long d = (long long)f - (long long)s->frame_bytes;
        int w = snprintf(list + k, sizeof list - k, "%s%+lld %s", i ? ", " : "", d, rej_kind_name(f, s->frame_bytes, s->a.line_bytes));
        if (w < 0) break;
        k += (size_t)w;
    }
    slog(s, "rejected units %s: %llu in this stream (16K %llu, lines %llu, other %llu, long %llu, trailer %llu, truncated %llu), "
            "in a row %u; last sizes vs frame: %s",
         why, (unsigned long long)(st->frames_incomplete + st->frames_oversize + st->frames_bad_trailer + st->frames_truncated),
         (unsigned long long)st->rej_block16k, (unsigned long long)st->rej_lines, (unsigned long long)st->rej_other,
         (unsigned long long)st->rej_long, (unsigned long long)st->frames_bad_trailer, (unsigned long long)st->frames_truncated,
         st->bad_run, n ? list : "none");
}

/* Pass-through supervision step (see rs_tx_poll_step). */
static void tx_step(rs_session *s, rs_tx_watch *w)
{
    int ev = 0, tr = rs_tx_poll_step(s->t, w, &ev);
    if (ev == 1) {
        CNT_ADD(tx_reinits, 1);
        slog(s, "pass-through re-init after monitor hot-plug: %s", rs_status_name(tr));
    } else if (ev == 2) {
        slog(s, "pass-through: %s (%s)", w->hdmi_audio ? "HDMI mode + audio" : "DVI (no HDMI block or EDID not ready)",
             rs_status_name(tr));
    }
}

/* One stream: fresh ring and assembler, I/O thread, work mode, frames until stop or a reason to end.
 * The caller has run the `pre` steps and sends the stop sequence afterwards. */
static int stream_once(rs_session *s, const rs_batch *go)
{
    s->ring = rs_ring_create(8, s->frame_bytes);
    if (!s->ring) return RS_OUT_IO;
    rs_asm_init(&s->a, s->ring, s->frame_bytes, NULL);
    s->a.line_bytes = (size_t)s->mode.width * 2u;
    s->a.side_cb = side_cb;
    s->a.side_ctx = s;
    s->audio_tail_n = 0;
    FLAG_SET(s->io_stop, 0);
    s->io_status = RS_OK;
    const char *rawp = getenv("RS_RAW_FILE");
    if (rawp && !g_raw) g_raw = fopen(rawp, "wb");
    pthread_t th;
    if (pthread_create(&th, NULL, io_thread, s) != 0) {
        slog(s, "could not start the USB stream thread");
        rs_ring_destroy(s->ring);
        s->ring = NULL;
        return RS_OUT_IO;
    }
    /* give the I/O thread time to queue its transfers before work mode. Normally `go` begins with the
     * driver's 100 ms wait after idle, which covers this (2026-11-23: the thread now starts during it). */
    if (go->n == 0 || go->step[0].kind != RS_STEP_SLEEP) {
        struct timespec qd = {0, 50 * 1000000L};
        nanosleep(&qd, NULL);
    }
    size_t failed = 0;
    int r = rs_run_batch(s->t, go, &failed);
    if (r != RS_OK) FLAG_SET(s->io_stop, 1);
    else {
        CNT_ADD(starts, 1);
        char det[96];
        if (s->mode.ntsc) snprintf(det, sizeof det, "%ux%u UYVY 59.94p, 48 kHz stereo", s->mode.width, s->mode.height);
        else snprintf(det, sizeof det, "%ux%u UYVY %up, 48 kHz stereo", s->mode.width, s->mode.height, s->mode.fps);
        if (!s->stream_start_ns) s->stream_start_ns = rs_monotonic_ns();
        pthread_mutex_lock(&s->mu);
        s->desc.width = s->mode.width;
        s->desc.height = s->mode.height;
        s->desc.fps = s->mode.fps;
        s->desc.ntsc = s->mode.ntsc;
        s->desc.usb_speed = s->usb_speed;
        s->desc.start_ns = s->stream_start_ns;
        pthread_mutex_unlock(&s->mu);
        set_input(s, RS_INPUT_OK, NULL);
        set_state(s, RS_STATE_STREAMING, RS_OK, det);
        led_update(s, RS_LEDSTATE_CAPTURING);
    }

    uint8_t *frame = malloc(s->frame_bytes);
    rs_frame_info fi;
    rs_tx_watch txw = {0};
    uint64_t next_poll = rs_monotonic_ns() + 1000000000ull;
    uint64_t last_frame = rs_monotonic_ns();
    int out = RS_OUT_IO;
    /* experiment knobs (defaults = normal behaviour): RS_HDCP_POLL_MS (0 = off), RS_MODE_POLL=0 */
    const char *ev = getenv("RS_HDCP_POLL_MS");
    uint64_t hdcp_poll_ns = (ev ? (uint64_t)strtoul(ev, NULL, 10) : 100u) * 1000000ull;
    ev = getenv("RS_MODE_POLL");
    int mode_poll = !(ev && strcmp(ev, "0") == 0);
    /* stall threshold: 150 ms, or 5 frame times at low rates (500 ms until 2026-11-20, 250 ms until 2026-11-23) */
    ev = getenv("RS_STALL_MS");
    uint64_t stall_ns = (ev ? (uint64_t)strtoul(ev, NULL, 10) : RS_STALL_MS_DEFAULT) * 1000000ull;
    if (!ev && s->mode.fps && 5000000000ull / s->mode.fps > stall_ns) stall_ns = 5000000000ull / s->mode.fps;
    if (stall_ns < 100000000ull) stall_ns = 100000000ull;
    ev = getenv("RS_BAD_RUN"); /* rejected units in a row that end the stream (0 = off) */
    unsigned bad_run_max = ev ? (unsigned)strtoul(ev, NULL, 10) : RS_BAD_RUN_MAX;
    ev = getenv("RS_BAD_RATE"); /* rejected units per second that end the stream (0 = off) */
    uint64_t bad_rate_max = ev ? strtoull(ev, NULL, 10) : RS_BAD_RATE_MAX;
    rs_rej_window rw = {0, 0};
    uint64_t next_hdcp = 0;
    int have_id = 0;
    uint8_t last_id = 0;
    while (!FLAG_GET(s->io_stop) && !FLAG_GET(s->stop_req) && frame) {
        if (rs_ring_pop_swap(s->ring, &frame, &fi, 20)) { /* no copy: buffers are exchanged */
            CNT_ADD(frames, 1);
            if (s->gap_from_ns) {
                slog(s, "picture back %llu ms after the last good frame", (unsigned long long)((fi.t_ns - s->gap_from_ns) / 1000000ull));
                s->gap_from_ns = 0;
            }
            if (have_id && fi.t_ns > last_frame) { /* pause that ended on its own (no restart) */
                uint64_t gap_ms = (fi.t_ns - last_frame) / 1000000ull;
                if (gap_ms >= 100) CNT_ADD(gaps_100ms, 1);
                if (gap_ms > CNT_GET(gap_max_ms)) CNT_SET(gap_max_ms, gap_ms);
            }
            last_frame = fi.t_ns;
            if (have_id) CNT_ADD(id_gaps, rs_frame_id_gap(last_id, fi.id));
            last_id = fi.id;
            have_id = 1;
            if (s->cb.on_video && !FLAG_GET(s->protected_flag)) {
                rs_video_frame vf = {frame, fi.len, s->mode.width, s->mode.height, fi.t_ns, fi.id, fi.t_start_ns};
                s->cb.on_video(s->cb.ctx, &vf);
            }
        }
        uint64_t now = rs_monotonic_ns();
        if (hdcp_poll_ns && now >= next_hdcp) { /* every 100 ms: encrypted input ends the stream at once */
            next_hdcp = now + hdcp_poll_ns;
            int enc = 0;
            if (rs_rx_read_hdcp(s->t, &enc) == RS_OK && enc) { FLAG_SET(s->protected_flag, 1); out = RS_OUT_PROTECTED; break; }
            led_update(s, RS_LEDSTATE_CAPTURING); /* follows recording/streaming within 100 ms; writes only on change */
            pic_update(s);
            vol_update(s);
            if (rs_tx_busy(&txw)) tx_step(s, &txw); /* pass-through re-init in small steps: frames keep flowing */
        }
        unsigned run = rs_asm_take_bad_run_peak(&s->a);
        if (bad_run_max && run >= bad_run_max) { /* the card keeps sending whole units of the wrong size: restart now */
            slog(s, "%u rejected units in a row (stream out of step): restarting", run);
            s->gap_from_ns = last_frame;
            out = RS_OUT_STALL;
            break;
        }
        uint64_t in_win = rs_rej_window_count(&rw, now, rs_asm_rejected(&s->a), RS_BAD_RATE_WINDOW_NS);
        if (bad_rate_max && in_win >= bad_rate_max) { /* good and bad units mixed: steady stutter, never a long run */
            slog(s, "%llu rejected units in the last second (stutter): restarting", (unsigned long long)in_win);
            s->gap_from_ns = last_frame;
            out = RS_OUT_STALL;
            break;
        }
        if (now - last_frame > stall_ns) { /* no complete frame for stall_ns: stall, HDMI lost or mode changed */
            slog(s, "no frames for %llu ms (stream stall, HDMI lost or changed): restarting", (unsigned long long)(stall_ns / 1000000ull));
            s->gap_from_ns = last_frame;
            out = RS_OUT_STALL;
            break;
        }
        if (now >= next_poll) {
            next_poll = now + 1000000000ull;
            CNT_SET(frames_rejected, s->rej_base + s->a.st.frames_incomplete + s->a.st.frames_bad_trailer +
                                     s->a.st.frames_truncated + s->a.st.frames_oversize);
            CNT_SET(ring_drops, s->ring_drop_base + rs_ring_dropped(s->ring));
            rs_mode now_mode; /* mode change without a stall (same size, other rate): restart in the new mode */
            if (mode_poll && rs_rx_read_mode(s->t, &now_mode) == RS_OK && now_mode.tmds_mhz &&
                (now_mode.width != s->mode.width || now_mode.height != s->mode.height || now_mode.fps != s->mode.fps ||
                 now_mode.interlaced != s->mode.interlaced)) {
                slog(s, "input mode changed: %ux%u%s %u fps -> %ux%u%s %u fps: restarting", s->mode.width, s->mode.height,
                     s->mode.interlaced ? "i" : "p", s->mode.fps, now_mode.width, now_mode.height,
                     now_mode.interlaced ? "i" : "p", now_mode.fps);
                out = RS_OUT_MODE;
                break;
            }
            transcript_rotate_open(s);
            if (!s->cfg.no_tx_watch && !FLAG_GET(s->tx_off) && !rs_tx_busy(&txw)) tx_step(s, &txw);
        }
    }
    if (FLAG_GET(s->stop_req)) out = RS_OUT_STOP;
    free(frame);
    FLAG_SET(s->io_stop, 1);
    pthread_join(th, NULL);
    if (g_raw) { fclose(g_raw); g_raw = NULL; }
    slog(s, "parser: units %llu ok %llu truncated %llu bad_trailer %llu stray_markers %llu side_blocks %llu bad_hdr %llu side_too_long %llu discarded %llu",
         (unsigned long long)s->a.parser.st.units_begun, (unsigned long long)s->a.parser.st.units_ok,
         (unsigned long long)s->a.parser.st.units_truncated, (unsigned long long)s->a.parser.st.units_bad_trailer,
         (unsigned long long)s->a.parser.st.stray_markers, (unsigned long long)s->a.parser.st.side_blocks,
         (unsigned long long)s->a.parser.st.bad_header_checksum, (unsigned long long)s->a.parser.st.side_too_long,
         (unsigned long long)s->a.parser.st.bytes_discarded);
    if (out == RS_OUT_STALL) log_rejects(s, "before the stall");
    const rs_asm_stats *st = &s->a.st;
    s->rej_base += st->frames_incomplete + st->frames_bad_trailer + st->frames_truncated + st->frames_oversize;
    CNT_SET(frames_rejected, s->rej_base);
    CNT_ADD(rej_block16k, st->rej_block16k);
    CNT_ADD(rej_lines, st->rej_lines);
    CNT_ADD(rej_other, st->rej_other);
    CNT_ADD(rej_long, st->rej_long);
    s->ring_drop_base += rs_ring_dropped(s->ring);
    CNT_SET(ring_drops, s->ring_drop_base);
    rs_ring_destroy(s->ring);
    s->ring = NULL;
    return out;
}

/* Opens the transcript and the card (host-injected transport in tests). */
static void open_card(rs_session *s, int *st, const char **detail)
{
    if (s->cfg.open_transport) {
        s->t = s->cfg.open_transport(s->cfg.open_ctx, s->log, st);
    } else {
        rs_usb_info info;
        s->t = rs_usb_open(s->log, &info, st, detail);
        if (s->t) { pthread_mutex_lock(&s->mu); s->usb_speed = info.speed; pthread_mutex_unlock(&s->mu); }
    }
    s->led_cur = -1;
}

/* Stop requested while the card was closed (between retries, e.g. console off): open it once more
 * for the stop LED preset. Same packets as the in-attempt path, behind the P1 version guard. */
static void led_stop_closed(rs_session *s)
{
    if (s->cfg.no_led) return;
    transcript_rotate_closed(s);
    s->log = fopen(s->transcript_path, "a");
    if (!s->log) return;
    int st = RS_OK;
    const char *detail = NULL;
    open_card(s, &st, &detail);
    if (s->t) {
        uint8_t ver = 0;
        if (rs_fpga_read_version(s->t, &ver) == RS_OK && ver == 0x64) led_update(s, RS_LEDSTATE_STOPPED);
        else slog(s, "LED on stop: FPGA version check failed, LED left alone");
    }
    close_attempt(s);
}

/* One attempt: open, bring up, stream until stop or failure. Returns the failure status
 * (RS_OK when stopped on request). */
static void edid_check(rs_session *s, const uint8_t want[256]);

static int run_attempt(rs_session *s)
{
    set_state(s, RS_STATE_INIT, RS_OK, "opening the card");
    transcript_rotate_closed(s);
    s->log = fopen(s->transcript_path, "a");
    if (!s->log) return RS_ERR_ARG;
    int st = RS_OK;
    const char *detail = NULL;
    FLAG_SET(s->protected_flag, 0); /* a previous attempt may have ended on HDCP without protected_wait (unplug, stop) */
    open_card(s, &st, &detail);
    if (!s->t) {
        slog(s, "open failed: %s %s", rs_status_name(st), detail ? detail : "");
        if (st == RS_ERR_NO_DEVICE || st == RS_OK) set_input(s, RS_INPUT_NO_DEVICE, NULL);
        return st ? st : RS_ERR_NO_DEVICE;
    }
    rs_bringup_report rep;
    uint8_t edid[256];
    pthread_mutex_lock(&s->mu);
    memcpy(edid, s->edid, sizeof edid);
    pthread_mutex_unlock(&s->mu);
    int r = rs_bringup(s->t, edid, bu_log, s, &rep);
    if (r != RS_OK) { slog(s, "bring-up failed: %s", rs_status_name(r)); return r; }
    edid_check(s, edid);
    memset(&s->mode, 0, sizeof s->mode);
    led_update(s, RS_LEDSTATE_WAITING);
    /* the chip may have been power-cycled: re-apply only when the host asked for an adjustment */
    if (s->pic_b || FLAG_GET(s->pic_c) != 128 || FLAG_GET(s->pic_s) != 128) s->pic_applied = FLAG_GET(s->pic_gen) + 1;
    else s->pic_applied = FLAG_GET(s->pic_gen);
    pic_update(s);
    if (s->vol_cap != 100 || FLAG_GET(s->vol_pt) != 100 || FLAG_GET(s->aux_cap) != 100 || FLAG_GET(s->aux_pt) != 100) s->vol_applied = FLAG_GET(s->vol_gen) + 1;
    else s->vol_applied = FLAG_GET(s->vol_gen);
    vol_update(s);

    /* guard as in `ripsawctl run`: FPGA idle, receiver locked at 1920 x 1080 */
    uint8_t ver = 0, r05 = 0, r06 = 0;
    rs_rx_status rx;
    r = rs_fpga_read_version(s->t, &ver);
    if (r == RS_OK) r = rs_i2c_read8(s->t, 0x20, 0x05, &r05);
    if (r == RS_OK) r = rs_i2c_read8(s->t, 0x20, 0x06, &r06);
    if (r == RS_OK) r = rs_rx_read_status(s->t, &rx);
    if (r != RS_OK) return r;
    int locked = (rx.io_6a & 0xE0) == 0xE0;
    if (r == RS_OK && locked) r = rs_rx_read_mode(s->t, &s->mode);
    if (r != RS_OK) return r;
    if (locked && s->mode.fps == 60) { /* 60 vs 59.94 (CP measurement, R5 reads) */
        unsigned lines = 0;
        if (rs_rx_read_cp_lines(s->t, &lines) == RS_OK) {
            int k = rs_mode_is_ntsc(s->mode.width, s->mode.height, 60, lines);
            s->mode.ntsc = k == 1;
            /* diagnostic (review item 12): the 60 / 59.94 references are only a few counts apart */
            slog(s, "frame rate check: CP measurement %u -> %s", lines, k == 1 ? "59.94" : k == 0 ? "60" : "unknown (treated as 60)");
        }
    }
    uint8_t res = 0, fr = 0;
    int supported = locked && rs_mode_fpga_codes(&s->mode, &res, &fr) == 0;
    if (ver != 0x64 || r06 != 0x00 || !supported || !s->t->stream_run) {
        if (locked)
            slog(s, "not ready to stream: FPGA 0x%02X/0x%02X/0x%02X, input %ux%u%s total %ux%u, TMDS %u MHz, %u fps%s", ver, r05,
                 r06, s->mode.width, s->mode.height, s->mode.interlaced ? "i" : "p", s->mode.htotal, s->mode.vtotal,
                 s->mode.tmds_mhz, s->mode.fps, supported ? "" : " (unsupported mode)");
        if (locked && !supported) {
            char d[64];
            snprintf(d, sizeof d, "Input: %ux%u%s %u Hz", s->mode.width, s->mode.height, s->mode.interlaced ? "i" : "p",
                     s->mode.fps);
            set_input(s, RS_INPUT_OUT_OF_RANGE, d);
        } else if (locked) {
            set_input(s, RS_INPUT_UNKNOWN, NULL);
        }
        if (!locked) {
            set_input(s, RS_INPUT_NO_SIGNAL, NULL);
            slog(s, "not ready to stream: FPGA 0x%02X/0x%02X/0x%02X, receiver not locked", ver, r05, r06);
            rs_rx_pll_gear(s->t, 0); /* P2: back to the input-select gear while there is no lock */
        }
        return RS_ERR_STATE;
    }
    s->frame_bytes = (size_t)s->mode.width * s->mode.height * 2u;
    if ((r = rs_rx_pll_gear(s->t, 1)) != RS_OK) return r; /* P2: TMDS PLL gear for the locked clock */
    int enc0 = 0;
    if ((r = rs_rx_read_hdcp(s->t, &enc0)) != RS_OK) return r;
    if (enc0) return protected_wait(s, s->mode.width, s->mode.height);
    if (r05 != 0x00) { /* left in work mode by a previous run: approved stop first */
        rs_batch stop;
        rs_build_run_stop(&stop);
        size_t f = 0;
        if ((r = rs_run_batch(s->t, &stop, &f)) != RS_OK) return r;
    }

    rs_batch start, stop;
    if (rs_build_run_start_mode(&start, res, fr) != 0) return RS_ERR_ARG;
    rs_build_run_stop(&stop);
    rs_batch pre = start, go = start;
    /* pre = format, flush, 100 ms, idle. go = the driver's 100 ms after idle, then work mode. The I/O
     * thread starts between them, so its start-up overlaps the driver's wait instead of adding to it. */
    pre.n = 6;
    go.step[0] = start.step[6];
    go.step[1] = start.step[7];
    go.n = 2;
    size_t failed = 0;
    /* Streams until stop, signal change or failure. A stall with the receiver still locked in the same
     * mode is restarted in place (2026-11-22): the same approved stop and start packets as a full
     * retry, without closing USB, the retry pause or the bring-up reads. At most RS_QUICK_MAX in
     * RS_QUICK_WINDOW_NS; beyond that, the full retry path runs as before. */
    uint64_t quick_t[RS_QUICK_MAX] = {0};
    unsigned quick_n = 0;
    for (;;) {
        if ((r = rs_run_batch(s->t, &pre, &failed)) != RS_OK) return r;
        int out = stream_once(s, &go);
        if (out == RS_OUT_PROTECTED && !FLAG_GET(s->stop_req) && s->io_status != RS_ERR_NO_DEVICE) {
            int sr = rs_run_batch(s->t, &stop, &failed);
            slog(s, "stop sequence (HDCP): %s", rs_status_name(sr));
            return protected_wait(s, s->mode.width, s->mode.height);
        }
        int result = FLAG_GET(s->stop_req) ? RS_OK : (out == RS_OUT_STALL || out == RS_OUT_MODE) ? RS_ERR_TIMEOUT
                                                                                       : (s->io_status != RS_OK ? s->io_status : RS_ERR_IO);
        if (s->io_status == RS_ERR_NO_DEVICE) return result;
        int sr = rs_run_batch(s->t, &stop, &failed); /* approved stop: idle + flush */
        slog(s, "stop sequence: %s", rs_status_name(sr));
        if (FLAG_GET(s->stop_req) || out != RS_OUT_STALL || sr != RS_OK) {
            if (!FLAG_GET(s->stop_req)) led_update(s, RS_LEDSTATE_WAITING);
            return result;
        }
        /* quick restart? receiver still locked, same mode, not encrypted, not too often */
        uint64_t now = rs_monotonic_ns();
        unsigned recent = 0;
        for (unsigned i = 0; i < RS_QUICK_MAX; i++)
            if (quick_t[i] && now - quick_t[i] < RS_QUICK_WINDOW_NS) recent++;
        rs_rx_status rx2;
        rs_mode m2;
        int enc = 0;
        int ok = recent < RS_QUICK_MAX && rs_rx_read_status(s->t, &rx2) == RS_OK && (rx2.io_6a & 0xE0) == 0xE0 &&
                 rs_rx_read_mode(s->t, &m2) == RS_OK && m2.width == s->mode.width && m2.height == s->mode.height &&
                 m2.fps == s->mode.fps && m2.interlaced == s->mode.interlaced && rs_rx_read_hdcp(s->t, &enc) == RS_OK && !enc;
        if (!ok) {
            led_update(s, RS_LEDSTATE_WAITING);
            if (recent >= RS_QUICK_MAX) slog(s, "%u quick restarts within %u s: full restart", recent, (unsigned)(RS_QUICK_WINDOW_NS / 1000000000ull));
            return result;
        }
        quick_t[quick_n++ % RS_QUICK_MAX] = now;
        CNT_ADD(quick_restarts, 1);
        slog(s, "quick restart (receiver still locked at %ux%u)", s->mode.width, s->mode.height);
    }
}

static void *worker(void *ctx)
{
    rs_session *s = ctx;
#ifdef __APPLE__
    IOPMAssertionID pm = 0;
    IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleSystemSleep, kIOPMAssertionLevelOn,
                                CFSTR("Ripsaw capture"), &pm);
#endif
    unsigned fails = 0; /* consecutive attempts without streaming */
    int led_stopped = 0;
    int prev_r = 1;     /* status of the previous attempt (1: none yet) */
    while (!FLAG_GET(s->stop_req)) {
        uint64_t starts_before = CNT_GET(starts);
        int r = run_attempt(s);
        if (FLAG_GET(s->stop_req) && s->t) { /* red steady like power-on, or off (host option) */
            led_update(s, RS_LEDSTATE_STOPPED);
            led_stopped = 1;
        }
        close_attempt(s);
        if (FLAG_GET(s->stop_req)) break;
        fails = (CNT_GET(starts) != starts_before || s->retry_soon) ? 1 : fails + 1;
        s->retry_soon = 0;
        uint64_t now = rs_monotonic_ns();
        if (FLAG_GET(s->quiet) && (r != s->quiet_r || fails == 1)) {
            FLAG_SET(s->quiet, 0);
            slog_always(s, "quiet wait ended after %u attempts: now %s", s->quiet_attempts, rs_status_name(r));
        }
        if (FLAG_GET(s->quiet)) {
            s->quiet_attempts++;
            if (now >= s->quiet_next_ns) {
                char in_detail[64];
                rs_input in = rs_session_input(s, in_detail, sizeof in_detail);
                slog_always(s, "still waiting for a picture (%s%s%s): %u attempts so far", in == RS_INPUT_NO_SIGNAL ? "no HDMI signal"
                            : in == RS_INPUT_NO_DEVICE ? "card not found" : rs_status_name(r), in_detail[0] ? ", " : "", in_detail,
                            s->quiet_attempts);
                s->quiet_next_ns = now + 600000000000ull;
            }
        } else if (fails >= 3 && r == prev_r) {
            set_state(s, RS_STATE_ERROR, r, rs_status_name(r)); /* the last loud cycle */
            set_state(s, RS_STATE_RECOVERING, r, "retrying");
            slog_always(s, "no picture after %u attempts (%s): retrying quietly, a summary follows every 10 minutes", fails,
                        rs_status_name(r));
            s->quiet_r = r;
            s->quiet_attempts = 0;
            s->quiet_since_ns = now;
            s->quiet_next_ns = now + 600000000000ull;
            FLAG_SET(s->quiet, 1);
        }
        prev_r = r;
        set_state(s, RS_STATE_ERROR, r, rs_status_name(r));
        set_state(s, RS_STATE_RECOVERING, r, "retrying");
        CNT_ADD(recoveries, 1);
        /* first retry after a stream ended (stall, mode change, signal loss): 100 ms; then the normal pace,
         * and 2.5 times slower after 5 minutes of quiet waiting (fewer USB transcript lines overnight) */
        unsigned pace = s->cfg.retry_ms ? s->cfg.retry_ms : 2000;
        if (FLAG_GET(s->quiet) && now - s->quiet_since_ns > 300000000000ull) pace = pace * 5 / 2;
        msleep_interruptible(s, fails == 1 ? 100 : pace);
    }
    if (!led_stopped) led_stop_closed(s); /* stopped between retries: the card was closed (2026-11-25) */
#ifdef __APPLE__
    if (pm) IOPMAssertionRelease(pm);
#endif
    set_state(s, RS_STATE_IDLE, RS_OK, "stopped");
    return NULL;
}

/* Which EDID the card holds now (R4 reads of the maker, product and both checksums). It differs
 * from the chosen one when the card was already up, because batch E runs only on a cold card. */
static void edid_check(rs_session *s, const uint8_t want[256])
{
    static const uint8_t at[] = {8, 9, 10, 11, 127, 255};
    uint8_t got[sizeof at];
    for (size_t i = 0; i < sizeof at; i++)
        if (rs_i2c_read8(s->t, 0x6C, at[i], &got[i]) != RS_OK) return;
    uint8_t rework[256];
    rs_edid_rework_build(rework);
    int kind = RS_EDID_UNKNOWN, same_rework = 1, same_razer = s->have_razer;
    for (size_t i = 0; i < sizeof at; i++) {
        if (got[i] != rework[at[i]]) same_rework = 0;
        if (s->have_razer && got[i] != s->edid_razer[at[i]]) same_razer = 0;
    }
    if (same_rework) kind = RS_EDID_REWORK;
    else if (same_razer) kind = RS_EDID_RAZER;
    int wanted = (int)rs_edid_identify(want, 256);
    if (kind != FLAG_GET(s->edid_active) || wanted != s->edid_logged_want) { /* once per change, not per retry */
        s->edid_logged_want = wanted;
        if (kind == wanted) slog(s, "EDID on the card: %s", rs_edid_kind_name((rs_edid_kind)kind));
        else slog(s, "EDID on the card: %s; %s applies after the card is replugged", rs_edid_kind_name((rs_edid_kind)kind),
                  rs_edid_kind_name((rs_edid_kind)wanted));
    }
    FLAG_SET(s->edid_active, kind);
}

int rs_session_set_edid(rs_session *s, int rework)
{
    if (!s) return RS_ERR_ARG;
    uint8_t img[256];
    if (rework) rs_edid_rework_build(img);
    else if (s->have_razer) memcpy(img, s->edid_razer, sizeof img);
    else return RS_ERR_STATE;
    pthread_mutex_lock(&s->mu);
    memcpy(s->edid, img, sizeof img);
    pthread_mutex_unlock(&s->mu);
    return RS_OK;
}

int rs_session_input_rate(rs_session *s, unsigned *fps, int *ntsc)
{
    if (!s || rs_session_input(s, NULL, 0) != RS_INPUT_OK) return 0;
    pthread_mutex_lock(&s->mu);
    unsigned f = s->desc.fps;
    int n = s->desc.ntsc;
    pthread_mutex_unlock(&s->mu);
    if (!f) return 0;
    if (fps) *fps = f;
    if (ntsc) *ntsc = n;
    return 1;
}

int rs_session_edid_active(rs_session *s) { return s ? FLAG_GET(s->edid_active) : 0; }

rs_session *rs_session_create(const rs_session_config *cfg, const rs_session_callbacks *cb)
{
    if (!cfg || (!cfg->edid_path && !cfg->edid_rework)) return NULL;
    rs_session *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->cfg = *cfg;
    snprintf(s->edid_path, sizeof s->edid_path, "%s", cfg->edid_path ? cfg->edid_path : "");
    snprintf(s->transcript_path, sizeof s->transcript_path, "%s",
             cfg->transcript_path ? cfg->transcript_path : "/tmp/libripsaw-transcript.txt");
    s->cfg.edid_path = s->edid_path;
    s->cfg.transcript_path = s->transcript_path;
    if (cb) s->cb = *cb;
    s->have_razer = cfg->edid_path && rs_edid_load(s->edid_path, s->edid_razer) == RS_OK &&
                    rs_edid_identify(s->edid_razer, 256) == RS_EDID_RAZER;
    if (cfg->edid_rework) rs_edid_rework_build(s->edid);
    else if (s->have_razer) memcpy(s->edid, s->edid_razer, sizeof s->edid);
    else { free(s); return NULL; }
    s->edid_logged_want = -1;
    pthread_mutex_init(&s->mu, NULL);
    s->state = RS_STATE_IDLE;
    FLAG_SET(s->pic_c, 128);
    FLAG_SET(s->pic_s, 128);
    FLAG_SET(s->led_level, 100);
    FLAG_SET(s->vol_cap, 100);
    FLAG_SET(s->vol_pt, 100);
    FLAG_SET(s->aux_cap, 100);
    FLAG_SET(s->aux_pt, 100);
    return s;
}

int rs_session_start(rs_session *s)
{
    if (!s) return RS_ERR_ARG;
    if (s->worker_running) return RS_ERR_STATE;
    FLAG_SET(s->stop_req, 0);
    if (pthread_create(&s->worker, NULL, worker, s) != 0) return RS_ERR_IO;
    s->worker_running = 1;
    return RS_OK;
}

void rs_session_stop(rs_session *s)
{
    if (!s || !s->worker_running) return;
    FLAG_SET(s->stop_req, 1);
    FLAG_SET(s->io_stop, 1);
    pthread_join(s->worker, NULL);
    s->worker_running = 0;
}

void rs_session_destroy(rs_session *s)
{
    if (!s) return;
    rs_session_stop(s);
    pthread_mutex_destroy(&s->mu);
    free(s);
}

rs_state rs_session_state(rs_session *s)
{
    pthread_mutex_lock(&s->mu);
    rs_state st = s->state;
    pthread_mutex_unlock(&s->mu);
    return st;
}

void rs_session_describe(rs_session *s, char *out, size_t cap)
{
    if (!out || !cap) return;
    if (!s) { snprintf(out, cap, "no session"); return; }
    char in_detail[64];
    rs_input in = rs_session_input(s, in_detail, sizeof in_detail);
    pthread_mutex_lock(&s->mu);
    unsigned dw = s->desc.width, dh = s->desc.height, dfps = s->desc.fps;
    int dntsc = s->desc.ntsc, usb_speed = s->desc.usb_speed ? s->desc.usb_speed : s->usb_speed;
    uint64_t start_ns = s->desc.start_ns;
    pthread_mutex_unlock(&s->mu);
    const char *speed = usb_speed == 5 ? "USB 10 Gb/s" : usb_speed == 4 ? "USB 5 Gb/s" : usb_speed == 3 ? "USB 2.0 (too slow)"
                      : usb_speed ? "USB (slow)" : "USB ?";
    if (in != RS_INPUT_OK) {
        const char *what = in == RS_INPUT_NO_SIGNAL ? "No HDMI signal" : in == RS_INPUT_OUT_OF_RANGE ? "Unsupported input"
                         : in == RS_INPUT_PROTECTED ? "HDCP-protected input (not captured)" : in == RS_INPUT_NO_DEVICE ? "Card not found"
                                                                                                : "Starting";
        snprintf(out, cap, "%s%s%s, %s", what, in_detail[0] ? ": " : "", in_detail, speed);
        return;
    }
    char rate[16];
    if (dntsc) snprintf(rate, sizeof rate, "59.94p");
    else snprintf(rate, sizeof rate, "%up", dfps);
    double mins = start_ns ? (double)(rs_monotonic_ns() - start_ns) / 60e9 : 0;
    double gaps = (double)CNT_GET(id_gaps);
    if (mins >= 1.0)
        snprintf(out, cap, "%ux%u %s, 48 kHz stereo, %s, %.1f missing frames/min, %llu restarts", dw, dh, rate,
                 speed, gaps / mins, (unsigned long long)(CNT_GET(recoveries) + CNT_GET(quick_restarts)));
    else
        snprintf(out, cap, "%ux%u %s, 48 kHz stereo, %s", dw, dh, rate, speed);
}

rs_input rs_session_input(rs_session *s, char *detail, size_t cap)
{
    if (!s) return RS_INPUT_UNKNOWN;
    pthread_mutex_lock(&s->mu);
    rs_input in = s->input;
    if (detail && cap) snprintf(detail, cap, "%s", s->input_detail);
    pthread_mutex_unlock(&s->mu);
    return in;
}

void rs_session_set_led_enabled(rs_session *s, int on)
{
    if (s) FLAG_SET(s->led_off, !on);
}

void rs_session_set_led_brightness(rs_session *s, int pct)
{
    if (s) FLAG_SET(s->led_level, pct < 0 ? 0 : pct > 100 ? 100 : pct);
}

void rs_session_set_led_off_on_stop(rs_session *s, int on)
{
    if (s) FLAG_SET(s->led_dark_on_stop, on ? 1 : 0);
}

void rs_session_set_tx_watch(rs_session *s, int on)
{
    if (s) FLAG_SET(s->tx_off, !on);
}

void rs_session_set_picture(rs_session *s, int brightness, int contrast, int saturation)
{
    if (!s) return;
    if (brightness < -128) brightness = -128;
    if (brightness > 127) brightness = 127;
    if (contrast < 0) contrast = 0;
    if (contrast > 255) contrast = 255;
    if (saturation < 0) saturation = 0;
    if (saturation > 255) saturation = 255;
    if (brightness == FLAG_GET(s->pic_b) && contrast == FLAG_GET(s->pic_c) && saturation == FLAG_GET(s->pic_s)) return;
    FLAG_SET(s->pic_b, brightness);
    FLAG_SET(s->pic_c, contrast);
    FLAG_SET(s->pic_s, saturation);
    __atomic_fetch_add(&s->pic_gen, 1u, __ATOMIC_RELEASE);
}

void rs_session_set_volume(rs_session *s, int capture_pct, int passthrough_pct)
{
    if (!s) return;
    capture_pct = capture_pct < 0 ? 0 : capture_pct > 100 ? 100 : capture_pct;
    passthrough_pct = passthrough_pct < 0 ? 0 : passthrough_pct > 100 ? 100 : passthrough_pct;
    if (capture_pct == FLAG_GET(s->vol_cap) && passthrough_pct == FLAG_GET(s->vol_pt)) return;
    FLAG_SET(s->vol_cap, capture_pct);
    FLAG_SET(s->vol_pt, passthrough_pct);
    __atomic_fetch_add(&s->vol_gen, 1u, __ATOMIC_RELEASE);
}

void rs_session_set_aux_volume(rs_session *s, int capture_pct, int passthrough_pct)
{
    if (!s) return;
    capture_pct = capture_pct < 0 ? 0 : capture_pct > 100 ? 100 : capture_pct;
    passthrough_pct = passthrough_pct < 0 ? 0 : passthrough_pct > 100 ? 100 : passthrough_pct;
    if (capture_pct == FLAG_GET(s->aux_cap) && passthrough_pct == FLAG_GET(s->aux_pt)) return;
    FLAG_SET(s->aux_cap, capture_pct);
    FLAG_SET(s->aux_pt, passthrough_pct);
    __atomic_fetch_add(&s->vol_gen, 1u, __ATOMIC_RELEASE);
}

void rs_session_set_activity(rs_session *s, int activity)
{
    if (s) FLAG_SET(s->activity, activity & (RS_ACT_RECORDING | RS_ACT_STREAMING));
}

void rs_session_get_counters(rs_session *s, rs_session_counters *c)
{
    if (!s || !c) return;
    /* every field is a uint64_t: copy each atomically (momentary inconsistency between fields is fine) */
    _Static_assert(sizeof s->cnt % sizeof(uint64_t) == 0, "counters must be uint64_t fields");
    const uint64_t *src = (const uint64_t *)&s->cnt;
    uint64_t *dst = (uint64_t *)c;
    for (size_t i = 0; i < sizeof s->cnt / sizeof(uint64_t); i++) dst[i] = __atomic_load_n(&src[i], __ATOMIC_RELAXED);
}
