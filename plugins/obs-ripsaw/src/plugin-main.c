/* obs-ripsaw: OBS Studio source "Razer Ripsaw" on top of libripsaw.
 * Async video (UYVY, any supported progressive mode) + audio (int16 stereo 48 kHz), synced by timestamps.
 * Independent interoperability implementation; not affiliated with Razer or AVerMedia. */
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <util/platform.h>
#ifdef _WIN32
#include <pthread.h>
/* from util/threading.h, which MinGW can't compile: its atomics need MSVC built-ins */
void os_set_thread_name(const char *name);
#else
#include <util/threading.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "aclock.h"
#include "edid.h"
#include "mode.h"
#include "platform.h"
#include "led.h"
#include "screen-render.h"
#include "screens.h"
#include "session.h"
#include "transcript.h"

/* not OBS's os_atomic_*: see the note at the includes */
static inline long rs_load(const volatile long *p) { return __atomic_load_n(p, __ATOMIC_SEQ_CST); }
static inline void rs_store(volatile long *p, long v) { __atomic_store_n(p, v, __ATOMIC_SEQ_CST); }

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("obs-ripsaw", "en-US")

MODULE_EXPORT const char *obs_module_description(void)
{
    return "Razer Ripsaw (RZ20-0178) capture source (independent implementation, not affiliated with Razer or AVerMedia)";
}

struct ripsaw_src {
    obs_source_t *source;
    rs_session *session;
    enum video_range_type range;
    enum video_colorspace space;
    float matrix[16], range_min[3], range_max[3];
    volatile long state; /* rs_state */
    uint64_t next_stats_ns; /* counters are logged once a minute */
    /* hiding stalls: the last frame stays on screen through a short stall (blanked after
     * RS_HOLD_NS without frames); missing audio is filled with silence so OBS sees one
     * continuous audio stream and does not add audio buffering after each restart. The timestamp
     * rules are in aclock.h (2026-11-24: never backwards, never older than 40 ms, fill at most 3 s) */
    pthread_mutex_t amu;
    rs_aclock ac;            /* audio timestamps (amu) */
    uint64_t last_video_ns;  /* when the last real frame was handed to OBS, 0 = none or blanked */
    /* status screens shown while there is no picture (screen-render.h, decision 019): video_tick picks
     * the screen, a render thread draws it at 60 fps (drifting shapes) and hands the frames to OBS */
    int opt_screens, opt_hold;    /* settings: show status screens, hold the last frame on short stalls */
    pthread_mutex_t smu;          /* guards scr_want/scr_detail and orders screen vs. card frames */
    int scr_want;                 /* rs_screen to show, -1 = none (smu) */
    char scr_detail[96];          /* its detail line (smu) */
    pthread_t scr_thread;
    volatile long scr_run;
    int scr_started;
    uint64_t blanks; /* counter for the log */
    int edid_choice;          /* 0 Razer original, 1 Ripsaw rework (decision 021), -1 before the first apply */
    int have_razer_edid;      /* the Razer file is in the plugin's Resources */
    uint64_t next_rate_ns;    /* frame-rate check, every 2 s */
    double rate_repeat_s;     /* last result: seconds between repeated frames, 0 = rates match */
};

#define RS_HOLD_NS 3000000000ull     /* keep the last frame up to 3 s without new frames */

/* Card LED follows OBS recording/streaming (batch L2 scheme). Sources register their session here;
 * frontend events arrive on the UI thread. */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static rs_session *g_sessions[4];
static volatile long g_activity;

static int frontend_activity(void)
{
    return (obs_frontend_recording_active() ? RS_ACT_RECORDING : 0) | (obs_frontend_streaming_active() ? RS_ACT_STREAMING : 0);
}

static void push_activity(int act)
{
    rs_store(&g_activity, act);
    pthread_mutex_lock(&g_mu);
    for (size_t i = 0; i < sizeof g_sessions / sizeof g_sessions[0]; i++)
        if (g_sessions[i]) rs_session_set_activity(g_sessions[i], act);
    pthread_mutex_unlock(&g_mu);
}

static void on_frontend_event(enum obs_frontend_event ev, void *unused)
{
    (void)unused;
    switch (ev) {
    case OBS_FRONTEND_EVENT_RECORDING_STARTED:
    case OBS_FRONTEND_EVENT_RECORDING_STOPPED:
    case OBS_FRONTEND_EVENT_STREAMING_STARTED:
    case OBS_FRONTEND_EVENT_STREAMING_STOPPED:
    case OBS_FRONTEND_EVENT_FINISHED_LOADING:
        push_activity(frontend_activity());
        break;
    default:
        break;
    }
}

static void register_session(rs_session *ss, int add)
{
    pthread_mutex_lock(&g_mu);
    for (size_t i = 0; i < sizeof g_sessions / sizeof g_sessions[0]; i++) {
        if (add && !g_sessions[i]) { g_sessions[i] = ss; break; }
        if (!add && g_sessions[i] == ss) { g_sessions[i] = NULL; break; }
    }
    pthread_mutex_unlock(&g_mu);
    if (add) rs_session_set_activity(ss, (int)rs_load(&g_activity));
}

static const char *ripsaw_get_name(void *unused)
{
    (void)unused;
    return obs_module_text("RipsawSource");
}

static void on_video(void *ctx, const rs_video_frame *f)
{
    struct ripsaw_src *s = ctx;
    /* while protected the session sends a generated frame; the native "Protected content" screen replaces it */
    if (s->opt_screens && rs_load(&s->state) == RS_STATE_PROTECTED) return;
    uint64_t now = os_gettime_ns();
    if (s->session && now >= s->next_stats_ns) {
        if (s->next_stats_ns) {
            rs_session_counters c;
            rs_session_get_counters(s->session, &c);
            blog(LOG_INFO,
                 "[obs-ripsaw] stats: %ux%u frames %llu rejected %llu ring_drops %llu id_gaps %llu audio_frames %llu "
                 "usb_ok %llu usb_timeouts %llu usb_errors %llu starts %llu recoveries %llu protected %llu tx_reinits %llu "
                 "silence_frames %llu audio_trimmed %llu audio_shifts %llu audio_late_skips %llu blanks %llu quick_restarts %llu "
                 "rej_16k %llu rej_lines %llu rej_other %llu rej_long %llu gaps_100ms %llu gap_max_ms %llu",
                 f->width, f->height, (unsigned long long)c.frames, (unsigned long long)c.frames_rejected,
                 (unsigned long long)c.ring_drops, (unsigned long long)c.id_gaps, (unsigned long long)c.audio_frames,
                 (unsigned long long)c.usb_ok, (unsigned long long)c.usb_timeouts, (unsigned long long)c.usb_errors,
                 (unsigned long long)c.starts, (unsigned long long)c.recoveries, (unsigned long long)c.protected_events,
                 (unsigned long long)c.tx_reinits, (unsigned long long)s->ac.silence,
                 (unsigned long long)s->ac.trimmed, (unsigned long long)s->ac.shifts,
                 (unsigned long long)s->ac.late_skips, (unsigned long long)s->blanks,
                 (unsigned long long)c.quick_restarts, (unsigned long long)c.rej_block16k, (unsigned long long)c.rej_lines,
                 (unsigned long long)c.rej_other, (unsigned long long)c.rej_long,
                 (unsigned long long)c.gaps_100ms, (unsigned long long)c.gap_max_ms);
        }
        s->next_stats_ns = now + 60000000000ull;
    }
    struct obs_source_frame2 frame;
    memset(&frame, 0, sizeof frame);
    frame.data[0] = (uint8_t *)f->data;
    frame.linesize[0] = f->width * 2;
    frame.width = f->width;
    frame.height = f->height;
    frame.timestamp = os_gettime_ns();
    frame.format = VIDEO_FORMAT_UYVY;
    frame.range = s->range;
    memcpy(frame.color_matrix, s->matrix, sizeof s->matrix);
    memcpy(frame.color_range_min, s->range_min, sizeof s->range_min);
    memcpy(frame.color_range_max, s->range_max, sizeof s->range_max);
    pthread_mutex_lock(&s->smu); /* the screen stops before the first card frame, never after it */
    s->scr_want = -1;
    obs_source_output_video2(s->source, &frame);
    pthread_mutex_unlock(&s->smu);
    pthread_mutex_lock(&s->amu);
    s->last_video_ns = frame.timestamp;
    pthread_mutex_unlock(&s->amu);
}

static void emit_audio(struct ripsaw_src *s, const int16_t *pcm, uint32_t frames, uint64_t ts)
{
    struct obs_source_audio au;
    memset(&au, 0, sizeof au);
    au.data[0] = (const uint8_t *)pcm;
    au.frames = frames;
    au.speakers = SPEAKERS_STEREO;
    au.format = AUDIO_FORMAT_16BIT;
    au.samples_per_sec = 48000;
    au.timestamp = ts;
    obs_source_output_audio(s->source, &au);
}

static void on_audio(void *ctx, const rs_audio_buffer *a)
{
    struct ripsaw_src *s = ctx;
    if (a->rate != 48000 || a->channels != 2 || a->frames == 0) return;
    uint64_t now = os_gettime_ns();
    pthread_mutex_lock(&s->amu);
    uint64_t ts;
    uint32_t skip;
    uint32_t n = rs_aclock_place(&s->ac, now, (uint32_t)a->frames, &ts, &skip);
    if (n) emit_audio(s, a->pcm + 2 * skip, n, ts);
    pthread_mutex_unlock(&s->amu);
}

/* Graphics thread, once per OBS frame: fill audio gaps with silence and blank the picture
 * only after a long gap (short stalls show the last frame). */
static void ripsaw_video_tick(void *data, float seconds)
{
    (void)seconds;
    struct ripsaw_src *s = data;
    static const int16_t zeros[2 * RS_AC_FILL_CHUNK]; /* 100 ms of stereo silence */
    uint64_t now = os_gettime_ns();
    int blank = 0;
    if (s->session && now >= s->next_rate_ns) { /* OBS's frame rate against the console's (59.94 vs 60) */
        s->next_rate_ns = now + 2000000000ull;
        unsigned fps = 0;
        int ntsc = 0;
        struct obs_video_info ovi = {0};
        double rep = 0;
        if (rs_session_input_rate(s->session, &fps, &ntsc) && obs_get_video_info(&ovi))
            rs_rate_mismatch(fps, ntsc, ovi.fps_num, ovi.fps_den, &rep);
        if ((rep > 0) != (s->rate_repeat_s > 0) && rep > 0)
            blog(LOG_WARNING, "[obs-ripsaw] OBS runs at %.3f fps but the input is %.3f Hz: one frame repeats or drops every %.1f s. "
                              "Set Settings > Video > Common FPS Values to match.",
                 (double)ovi.fps_num / ovi.fps_den, ntsc ? fps * 1000.0 / 1001.0 : (double)fps, rep);
        s->rate_repeat_s = rep;
    }
    pthread_mutex_lock(&s->amu);
    uint64_t ats;
    uint32_t n;
    while ((n = rs_aclock_fill(&s->ac, now, &ats)) != 0) emit_audio(s, zeros, n, ats);
    long st = rs_load(&s->state);
    uint64_t hold = s->opt_hold ? RS_HOLD_NS : 0;
    int protected_now = st == RS_STATE_PROTECTED && s->opt_screens;
    int no_picture = protected_now || (st != RS_STATE_STREAMING && st != RS_STATE_PROTECTED && st != RS_STATE_IDLE &&
                                       (s->last_video_ns == 0 || now - s->last_video_ns > hold));
    if (no_picture && s->last_video_ns) {
        s->last_video_ns = 0;
        s->blanks++;
        blank = 1;
    }
    pthread_mutex_unlock(&s->amu);
    if (!no_picture) return;
    if (!s->opt_screens) {
        if (blank) obs_source_output_video2(s->source, NULL);
        return;
    }
    /* status screen for the reason there is no picture; the render thread draws it */
    char detail[96] = "";
    rs_input in = s->session ? rs_session_input(s->session, detail, sizeof detail) : RS_INPUT_NO_DEVICE;
    rs_screen kind = protected_now                 ? RS_SCREEN_PROTECTED
                     : in == RS_INPUT_NO_DEVICE    ? RS_SCREEN_NO_DEVICE
                     : in == RS_INPUT_NO_SIGNAL    ? RS_SCREEN_NO_SIGNAL
                     : in == RS_INPUT_OUT_OF_RANGE ? RS_SCREEN_OUT_OF_RANGE
                     : in == RS_INPUT_PROTECTED    ? RS_SCREEN_PROTECTED
                                                   : RS_SCREEN_CONNECTING;
    pthread_mutex_lock(&s->smu);
    s->scr_want = (int)kind;
    snprintf(s->scr_detail, sizeof s->scr_detail, "%s", detail);
    pthread_mutex_unlock(&s->smu);
}

/* Draws the selected status screen at 60 fps while one is wanted; idles otherwise. */
static void *screen_thread(void *data)
{
    struct ripsaw_src *s = data;
    os_set_thread_name("ripsaw-screens");
    rs_scr *r = NULL;
    uint64_t t0 = os_gettime_ns(), next = 0;
    while (rs_load(&s->scr_run)) {
        char detail[96];
        pthread_mutex_lock(&s->smu);
        int want = s->scr_want;
        memcpy(detail, s->scr_detail, sizeof detail);
        pthread_mutex_unlock(&s->smu);
        if (want < 0) {
            next = 0;
            os_sleep_ms(15);
            continue;
        }
        if (!r && !(r = rs_scr_create(1920, 1080))) {
            blog(LOG_ERROR, "[obs-ripsaw] status screen renderer could not start");
            os_sleep_ms(1000);
            continue;
        }
        rs_scr_set(r, (rs_screen)want, detail);
        uint64_t now = os_gettime_ns();
        size_t stride = 0;
        const uint8_t *px = rs_scr_frame(r, (double)(now - t0) / 1e9, &stride);
        struct obs_source_frame2 frame;
        memset(&frame, 0, sizeof frame);
        frame.data[0] = (uint8_t *)px;
        frame.linesize[0] = (uint32_t)stride;
        frame.width = 1920;
        frame.height = 1080;
        frame.timestamp = now;
        frame.format = VIDEO_FORMAT_BGRA;
        frame.range = VIDEO_RANGE_FULL;
        pthread_mutex_lock(&s->smu);
        if (s->scr_want == want) obs_source_output_video2(s->source, &frame);
        pthread_mutex_unlock(&s->smu);
        next = next ? next + 16666667ull : now + 16666667ull; /* 60 fps */
        uint64_t after = os_gettime_ns();
        if (next > after) os_sleepto_ns(next);
        else next = after;
    }
    rs_scr_destroy(r);
    return NULL;
}

static void on_state(void *ctx, rs_state st, int status, const char *detail)
{
    struct ripsaw_src *s = ctx;
    rs_store(&s->state, (long)st);
    blog(st == RS_STATE_ERROR ? LOG_WARNING : LOG_INFO, "[obs-ripsaw] state %s (%d) %s", rs_state_name(st), status,
         detail ? detail : "");
    /* short stalls keep the last frame (video_tick blanks after RS_HOLD_NS); a stop blanks at once */
    if (st == RS_STATE_IDLE) {
        pthread_mutex_lock(&s->smu);
        s->scr_want = -1;
        obs_source_output_video2(s->source, NULL);
        pthread_mutex_unlock(&s->smu);
        pthread_mutex_lock(&s->amu);
        s->last_video_ns = 0;
        rs_aclock_reset(&s->ac);
        pthread_mutex_unlock(&s->amu);
    }
}

static void on_log(void *ctx, const char *line)
{
    (void)ctx;
    blog(LOG_INFO, "[obs-ripsaw] %s", line);
}

static void apply_color(struct ripsaw_src *s, obs_data_t *settings)
{
    s->range = obs_data_get_int(settings, "color_range") == 0 ? VIDEO_RANGE_PARTIAL : VIDEO_RANGE_FULL;
    s->space = obs_data_get_int(settings, "color_space") == 601 ? VIDEO_CS_601 : VIDEO_CS_709;
    video_format_get_parameters_for_format(s->space, s->range, VIDEO_FORMAT_UYVY, s->matrix, s->range_min, s->range_max);
}

static void apply_options(struct ripsaw_src *s, obs_data_t *settings)
{
    s->opt_screens = obs_data_get_bool(settings, "status_screens");
    s->opt_hold = obs_data_get_bool(settings, "hold_frame");
    if (!s->opt_screens) { /* screens switched off: stop drawing them */
        pthread_mutex_lock(&s->smu);
        s->scr_want = -1;
        pthread_mutex_unlock(&s->smu);
    }
    int want_edid = (int)obs_data_get_int(settings, "edid") == 1 || !s->have_razer_edid;
    if (s->session && s->edid_choice != -1 && want_edid != s->edid_choice) {
        if (rs_session_set_edid(s->session, want_edid) == RS_OK)
            blog(LOG_INFO, "[obs-ripsaw] EDID set to %s: it applies the next time the card is plugged in",
                 want_edid ? "Ripsaw rework" : "Razer original");
    }
    if (s->session) s->edid_choice = want_edid;
    if (s->session) {
        rs_session_set_led_enabled(s->session, obs_data_get_bool(settings, "led_status"));
        rs_session_set_led_off_on_stop(s->session, obs_data_get_bool(settings, "led_off_on_quit"));
        rs_session_set_led_brightness(s->session, (int)obs_data_get_int(settings, "led_brightness"));
        rs_session_set_tx_watch(s->session, obs_data_get_bool(settings, "tx_watch"));
        rs_session_set_picture(s->session, (int)obs_data_get_int(settings, "card_brightness"),
                               (int)obs_data_get_int(settings, "card_contrast"),
                               (int)obs_data_get_int(settings, "card_saturation"));
        rs_session_set_volume(s->session, (int)obs_data_get_int(settings, "vol_capture"),
                              (int)obs_data_get_int(settings, "vol_passthrough"));
        rs_session_set_aux_volume(s->session, (int)obs_data_get_int(settings, "aux_capture"),
                                  (int)obs_data_get_int(settings, "aux_passthrough"));
    }
}

static void make_transcript_path(char *out, size_t cap)
{
    char dir[1024];
    rs_plat_log_dir(dir, sizeof dir);
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    char stamp[64];
    strftime(stamp, sizeof stamp, "%Y-%m-%d-%H%M%S", &tmv);
    snprintf(out, cap, "%s/transcript-%s.txt", dir, stamp);
}

static void *ripsaw_create(obs_data_t *settings, obs_source_t *source)
{
    struct ripsaw_src *s = bzalloc(sizeof *s);
    s->source = source;
    pthread_mutex_init(&s->amu, NULL);
    pthread_mutex_init(&s->smu, NULL);
    s->scr_want = -1;
    apply_color(s, settings);
    apply_options(s, settings);
    rs_store(&s->scr_run, 1);
    s->scr_started = pthread_create(&s->scr_thread, NULL, screen_thread, s) == 0;
    if (!s->scr_started) blog(LOG_ERROR, "[obs-ripsaw] could not start the status screen thread");
    /* capture card: show each frame as soon as it arrives instead of buffering for smooth timing (lower latency) */
    obs_source_set_async_unbuffered(source, true);
    /* EDID (decision 021): the Razer file is optional; without it the built-in "Ripsaw rework" is used */
    char *edid = obs_module_file("ripsaw-edid.bin");
    s->have_razer_edid = edid != NULL;
    s->edid_choice = -1;
    int rework = obs_data_get_int(settings, "edid") == 1 || !edid;
    if (!edid && obs_data_get_int(settings, "edid") != 1)
        blog(LOG_INFO, "[obs-ripsaw] no Razer EDID file in the plugin: using the Ripsaw rework EDID");
    char tpath[1200]; /* folder (1023) + name + time stamp (63) */
    make_transcript_path(tpath, sizeof tpath);
    rs_session_config cfg = {rework ? NULL : edid, tpath, 0, 0, 0, NULL, NULL, rework};
    rs_session_callbacks cb = {on_video, on_audio, on_state, on_log, s};
    s->session = rs_session_create(&cfg, &cb);
    bfree(edid);
    if (!s->session) {
        blog(LOG_ERROR, "[obs-ripsaw] session create failed (EDID file not a pinned image?)");
        return s;
    }
    blog(LOG_INFO, "[obs-ripsaw] USB transcript: %s", tpath);
    register_session(s->session, 1);
    apply_options(s, settings); /* LED / pass-through options need the session */
    rs_session_start(s->session);
    return s;
}

static void ripsaw_destroy(void *data)
{
    struct ripsaw_src *s = data;
    if (s->session) {
        register_session(s->session, 0);
        rs_session_destroy(s->session); /* stops streaming (LED back to red) and joins threads */
    }
    if (s->scr_started) {
        rs_store(&s->scr_run, 0);
        pthread_join(s->scr_thread, NULL);
    }
    pthread_mutex_destroy(&s->smu);
    pthread_mutex_destroy(&s->amu);
    bfree(s);
}

static void ripsaw_update(void *data, obs_data_t *settings)
{
    apply_color((struct ripsaw_src *)data, settings);
    apply_options((struct ripsaw_src *)data, settings);
}

static void ripsaw_defaults(obs_data_t *settings)
{
    obs_data_set_default_int(settings, "color_range", 1); /* measured: the card outputs BT.709 full range (docs/test-report.md) */
    obs_data_set_default_int(settings, "color_space", 709);
    obs_data_set_default_bool(settings, "led_status", true);
    obs_data_set_default_bool(settings, "led_off_on_quit", false);
    obs_data_set_default_int(settings, "led_brightness", 100);
    obs_data_set_default_bool(settings, "status_screens", true);
    obs_data_set_default_bool(settings, "hold_frame", true);
    obs_data_set_default_bool(settings, "tx_watch", true);
    obs_data_set_default_int(settings, "card_brightness", 0);
    obs_data_set_default_int(settings, "card_contrast", 128);
    obs_data_set_default_int(settings, "card_saturation", 128);
    obs_data_set_default_int(settings, "vol_capture", 100);
    obs_data_set_default_int(settings, "vol_passthrough", 100);
    obs_data_set_default_int(settings, "aux_capture", 100);
    obs_data_set_default_int(settings, "aux_passthrough", 100);
    obs_data_set_default_int(settings, "edid", 1); /* Ripsaw rework: tested on the card with the console 2026-11-25 */
}

static obs_properties_t *ripsaw_properties(void *data)
{
    struct ripsaw_src *src = data;
    obs_properties_t *props = obs_properties_create();
    char info[256];
    rs_session_describe(src ? src->session : NULL, info, sizeof info);
    obs_property_t *ip = obs_properties_add_text(props, "input_info", obs_module_text("InputInfo"), OBS_TEXT_INFO);
    obs_property_set_long_description(ip, info);
    obs_property_text_set_info_word_wrap(ip, true);
    char label[300];
    snprintf(label, sizeof label, "%s: %s", obs_module_text("InputInfo"), info);
    obs_property_set_description(ip, label);
    if (src && src->rate_repeat_s > 0) {
        unsigned fps = 0;
        int ntsc = 0;
        struct obs_video_info ovi;
        if (src->session && rs_session_input_rate(src->session, &fps, &ntsc) && obs_get_video_info(&ovi)) {
            char rl[400];
            snprintf(rl, sizeof rl, obs_module_text("RateMismatch"), (double)ovi.fps_num / ovi.fps_den,
                     ntsc ? fps * 1000.0 / 1001.0 : (double)fps, src->rate_repeat_s);
            obs_property_t *rp = obs_properties_add_text(props, "rate_note", rl, OBS_TEXT_INFO);
            obs_property_text_set_info_type(rp, OBS_TEXT_INFO_WARNING);
            obs_property_text_set_info_word_wrap(rp, true);
        }
    }
    obs_property_t *ep = obs_properties_add_list(props, "edid", obs_module_text("Edid"), OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
    if (!src || src->have_razer_edid) obs_property_list_add_int(ep, obs_module_text("Edid.Razer"), 0);
    obs_property_list_add_int(ep, obs_module_text("Edid.Rework"), 1);
    char el[400];
    int active = src && src->session ? rs_session_edid_active(src->session) : 0;
    snprintf(el, sizeof el, obs_module_text("Edid.Note"), active == RS_EDID_REWORK ? "Ripsaw rework" : active == RS_EDID_RAZER ? "Razer original" : "-");
    obs_property_t *en = obs_properties_add_text(props, "edid_note", el, OBS_TEXT_INFO);
    obs_property_text_set_info_word_wrap(en, true);
    obs_property_t *r = obs_properties_add_list(props, "color_range", obs_module_text("ColorRange"), OBS_COMBO_TYPE_LIST,
                                                OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(r, obs_module_text("ColorRange.Partial"), 0);
    obs_property_list_add_int(r, obs_module_text("ColorRange.Full"), 1);
    obs_property_t *c = obs_properties_add_list(props, "color_space", obs_module_text("ColorSpace"), OBS_COMBO_TYPE_LIST,
                                                OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(c, "BT.709", 709);
    obs_property_list_add_int(c, "BT.601", 601);
    obs_properties_add_bool(props, "led_status", obs_module_text("LedStatus"));
    obs_properties_add_bool(props, "led_off_on_quit", obs_module_text("LedOffOnQuit"));
    obs_property_t *lb = obs_properties_add_int_slider(props, "led_brightness", obs_module_text("LedBrightness"), 0, 100, 1);
    obs_property_int_set_suffix(lb, " %");
    obs_properties_add_bool(props, "status_screens", obs_module_text("StatusScreens"));
    obs_properties_add_bool(props, "hold_frame", obs_module_text("HoldFrame"));
    obs_properties_add_bool(props, "tx_watch", obs_module_text("TxWatch"));
    obs_properties_add_int_slider(props, "card_brightness", obs_module_text("CardBrightness"), -128, 127, 1);
    obs_properties_add_int_slider(props, "card_contrast", obs_module_text("CardContrast"), 0, 255, 1);
    obs_properties_add_int_slider(props, "card_saturation", obs_module_text("CardSaturation"), 0, 255, 1);
    obs_property_t *vc = obs_properties_add_int_slider(props, "vol_capture", obs_module_text("VolCapture"), 0, 100, 1);
    obs_property_int_set_suffix(vc, " %");
    obs_property_t *vp = obs_properties_add_int_slider(props, "vol_passthrough", obs_module_text("VolPassthrough"), 0, 100, 1);
    obs_property_int_set_suffix(vp, " %");
    obs_property_t *ac = obs_properties_add_int_slider(props, "aux_capture", obs_module_text("AuxCapture"), 0, 100, 1);
    obs_property_int_set_suffix(ac, " %");
    obs_property_t *ap = obs_properties_add_int_slider(props, "aux_passthrough", obs_module_text("AuxPassthrough"), 0, 100, 1);
    obs_property_int_set_suffix(ap, " %");
    return props;
}

static struct obs_source_info ripsaw_source_info = {
    .id = "ripsaw_source",
    .type = OBS_SOURCE_TYPE_INPUT,
    .output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE,
    .get_name = ripsaw_get_name,
    .create = ripsaw_create,
    .destroy = ripsaw_destroy,
    .update = ripsaw_update,
    .get_defaults = ripsaw_defaults,
    .get_properties = ripsaw_properties,
    .video_tick = ripsaw_video_tick,
    .icon_type = OBS_ICON_TYPE_CAMERA,
};

#define RS_TRANSCRIPT_MAX_AGE_S (14ll * 24 * 3600) /* USB transcripts older than 14 days are deleted at load */

static void cleanup_transcripts(void)
{
    char dir[1024];
    rs_plat_log_dir(dir, sizeof dir);
    int n = rs_tr_cleanup(dir, "transcript-", RS_TRANSCRIPT_MAX_AGE_S, (long long)time(NULL));
    if (n > 0) blog(LOG_INFO, "[obs-ripsaw] deleted %d USB transcript file(s) older than 14 days from %s", n, dir);
}

bool obs_module_load(void)
{
    cleanup_transcripts();
    obs_register_source(&ripsaw_source_info);
    obs_frontend_add_event_callback(on_frontend_event, NULL);
#if defined(_WIN32)
    blog(LOG_INFO, "[obs-ripsaw] loaded (libripsaw, Windows x64)");
#else
    blog(LOG_INFO, "[obs-ripsaw] loaded (libripsaw, arm64)");
#endif
    return true;
}

void obs_module_unload(void)
{
    obs_frontend_remove_event_callback(on_frontend_event, NULL);
}
