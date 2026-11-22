/* obs-ripsaw: OBS Studio source "Razer Ripsaw" on top of libripsaw.
^ * Async video (UYVY, any supported progressive mode) + audio (int16 stereo 48 kHz), synced by timestamps.
 * Independent interoperability implementation; not affiliated with Razer or AVerMedia. */
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <util/platform.h>
#include <util/threading.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "led.h"
#include "screens.h"
#include "session.h"
#include "transcript.h"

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
     * continuous audio stream and does not add audio buffering after each restart */
    pthread_mutex_t amu;
    uint64_t audio_end_ns;   /* timestamp just after the last audio sample handed to OBS, 0 = none */
    uint64_t last_video_ns;  /* when the last real frame was handed to OBS, 0 = none or blanked */
    int last_was_fill;       /* the last audio handed to OBS was generated silence */
    /* status screens (screens.h) shown while there is no picture */
    int opt_screens, opt_hold;    /* settings: show status screens, hold the last frame on short stalls */
    uint8_t *screen_buf;          /* 1920x1080 UYVY, allocated on first use */
    int screen_shown;             /* rs_screen on screen now, -1 = none */
    char screen_detail[64];
    float scr_matrix[16], scr_min[3], scr_max[3]; /* screens are drawn in BT.709 full range */
    uint64_t silence_frames, audio_shifts, audio_trimmed, blanks; /* counters for the log */
};

#define RS_HOLD_NS 3000000000ull     /* keep the last frame up to 3 s without new frames */
#define RS_FILL_MAX_NS 3000000000ull /* fill audio gaps up to 3 s; longer = signal gone, stop */
#define RS_FILL_AFTER_NS 40000000ull /* start filling when audio is 40 ms overdue */
#define RS_SHIFT_MAX_NS 100000000ull /* audio up to 100 ms earlier than the stream end is moved up to it */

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
    os_atomic_set_long(&g_activity, act);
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
    if (add) rs_session_set_activity(ss, (int)os_atomic_load_long(&g_activity));
}

static const char *ripsaw_get_name(void *unused)
{
    (void)unused;
    return obs_module_text("RipsawSource");
}

static void on_video(void *ctx, const rs_video_frame *f)
{
    struct ripsaw_src *s = ctx;
    uint64_t now = os_gettime_ns();
    if (s->session && now >= s->next_stats_ns) {
        if (s->next_stats_ns) {
            rs_session_counters c;
            rs_session_get_counters(s->session, &c);
            blog(LOG_INFO,
                 "[obs-ripsaw] stats: %ux%u frames %llu rejected %llu ring_drops %llu id_gaps %llu audio_frames %llu "
                 "usb_ok %llu usb_timeouts %llu usb_errors %llu starts %llu recoveries %llu protected %llu tx_reinits %llu "
                 "silence_frames %llu audio_trimmed %llu audio_shifts %llu blanks %llu quick_restarts %llu "
                 "rej_16k %llu rej_lines %llu rej_other %llu rej_long %llu gaps_100ms %llu gap_max_ms %llu",
                 f->width, f->height, (unsigned long long)c.frames, (unsigned long long)c.frames_rejected,
                 (unsigned long long)c.ring_drops, (unsigned long long)c.id_gaps, (unsigned long long)c.audio_frames,
                 (unsigned long long)c.usb_ok, (unsigned long long)c.usb_timeouts, (unsigned long long)c.usb_errors,
                 (unsigned long long)c.starts, (unsigned long long)c.recoveries, (unsigned long long)c.protected_events,
                 (unsigned long long)c.tx_reinits, (unsigned long long)s->silence_frames,
                 (unsigned long long)s->audio_trimmed, (unsigned long long)s->audio_shifts, (unsigned long long)s->blanks,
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
    obs_source_output_video2(s->source, &frame);
    pthread_mutex_lock(&s->amu);
    s->last_video_ns = frame.timestamp;
    s->screen_shown = -1;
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
    /* timestamp of the first sample: now minus the buffer's duration */
    uint64_t dur = (uint64_t)a->frames * 1000000000ull / a->rate;
    uint64_t now = os_gettime_ns();
    uint64_t ts = now > dur ? now - dur : now;
    const int16_t *pcm = a->pcm;
    uint32_t frames = (uint32_t)a->frames;
    pthread_mutex_lock(&s->amu);
    if (s->audio_end_ns && ts < s->audio_end_ns && s->audio_end_ns - ts <= RS_SHIFT_MAX_NS) {
        if (s->last_was_fill) {
            /* after a silence fill: drop the overlapping samples so the audio stays on real time
             * (shifting would add the overlap as permanent delay at every stall) */
            uint64_t skip = (s->audio_end_ns - ts) * 48000ull / 1000000000ull;
            s->audio_trimmed += skip < frames ? skip : frames;
            if (skip >= frames) { pthread_mutex_unlock(&s->amu); return; }
            pcm += 2 * skip;
            frames -= (uint32_t)skip;
            dur = (uint64_t)frames * 1000000000ull / 48000ull;
        } else {
            s->audio_shifts++; /* arrival jitter: keep samples back to back */
        }
        ts = s->audio_end_ns;
    }
    s->audio_end_ns = ts + dur;
    s->last_was_fill = 0;
    emit_audio(s, pcm, frames, ts);
    pthread_mutex_unlock(&s->amu);
}

/* Graphics thread, once per OBS frame: fill audio gaps with silence and blank the picture
 * only after a long gap (short stalls show the last frame). */
static void ripsaw_video_tick(void *data, float seconds)
{
    (void)seconds;
    struct ripsaw_src *s = data;
    static const int16_t zeros[2 * 4800]; /* 100 ms of stereo silence */
    uint64_t now = os_gettime_ns();
    int blank = 0;
    pthread_mutex_lock(&s->amu);
    if (s->audio_end_ns && now > s->audio_end_ns + RS_FILL_AFTER_NS) {
        if (now - s->audio_end_ns > RS_FILL_MAX_NS) {
            s->audio_end_ns = 0; /* signal gone: stop filling; the next real audio starts fresh */
        } else {
            uint64_t upto = now - RS_FILL_AFTER_NS / 2; /* stay a little behind real time */
            while (s->audio_end_ns + 1000000ull < upto) {
                uint64_t gap = upto - s->audio_end_ns;
                uint32_t n = (uint32_t)(gap * 48000ull / 1000000000ull);
                if (n > 4800) n = 4800;
                if (n == 0) break;
                emit_audio(s, zeros, n, s->audio_end_ns);
                s->audio_end_ns += (uint64_t)n * 1000000000ull / 48000ull;
                s->silence_frames += n;
                s->last_was_fill = 1;
            }
        }
    }
    long st = os_atomic_load_long(&s->state);
    uint64_t hold = s->opt_hold ? RS_HOLD_NS : 0;
    int no_picture = st != RS_STATE_STREAMING && st != RS_STATE_PROTECTED && st != RS_STATE_IDLE &&
                     (s->last_video_ns == 0 || now - s->last_video_ns > hold);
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
    /* status screen for the reason there is no picture; redrawn only when it changes */
    char detail[64] = "";
    rs_input in = s->session ? rs_session_input(s->session, detail, sizeof detail) : RS_INPUT_NO_DEVICE;
    rs_screen kind = in == RS_INPUT_NO_DEVICE ? RS_SCREEN_NO_DEVICE
                     : in == RS_INPUT_NO_SIGNAL ? RS_SCREEN_NO_SIGNAL
                     : in == RS_INPUT_OUT_OF_RANGE ? RS_SCREEN_OUT_OF_RANGE
                     : in == RS_INPUT_PROTECTED ? RS_SCREEN_PROTECTED
                                                : RS_SCREEN_CONNECTING;
    if ((int)kind == s->screen_shown && strcmp(detail, s->screen_detail) == 0) return;
    if (!s->screen_buf) s->screen_buf = bmalloc(1920u * 1080u * 2u);
    rs_make_screen(s->screen_buf, 1920, 1080, kind, detail[0] ? detail : NULL);
    struct obs_source_frame2 frame;
    memset(&frame, 0, sizeof frame);
    frame.data[0] = s->screen_buf;
    frame.linesize[0] = 1920 * 2;
    frame.width = 1920;
    frame.height = 1080;
    frame.timestamp = now;
    frame.format = VIDEO_FORMAT_UYVY;
    frame.range = VIDEO_RANGE_FULL;
    memcpy(frame.color_matrix, s->scr_matrix, sizeof s->scr_matrix);
    memcpy(frame.color_range_min, s->scr_min, sizeof s->scr_min);
    memcpy(frame.color_range_max, s->scr_max, sizeof s->scr_max);
    obs_source_output_video2(s->source, &frame);
    s->screen_shown = (int)kind;
    snprintf(s->screen_detail, sizeof s->screen_detail, "%s", detail);
}

static void on_state(void *ctx, rs_state st, int status, const char *detail)
{
    struct ripsaw_src *s = ctx;
    os_atomic_set_long(&s->state, (long)st);
    blog(st == RS_STATE_ERROR ? LOG_WARNING : LOG_INFO, "[obs-ripsaw] state %s (%d) %s", rs_state_name(st), status,
         detail ? detail : "");
    /* short stalls keep the last frame (video_tick blanks after RS_HOLD_NS); a stop blanks at once */
    if (st == RS_STATE_IDLE) {
        obs_source_output_video2(s->source, NULL);
        pthread_mutex_lock(&s->amu);
        s->last_video_ns = 0;
        s->audio_end_ns = 0;
        s->screen_shown = -1;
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
    s->screen_shown = -1; /* redraw */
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
    const char *home = getenv("HOME");
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/Library/Logs/obs-ripsaw", home ? home : "/tmp");
    mkdir(dir, 0755);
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
    s->screen_shown = -1;
    video_format_get_parameters_for_format(VIDEO_CS_709, VIDEO_RANGE_FULL, VIDEO_FORMAT_UYVY, s->scr_matrix, s->scr_min,
                                           s->scr_max);
    apply_color(s, settings);
    apply_options(s, settings);
    /* capture card: show each frame as soon as it arrives instead of buffering for smooth timing (lower latency) */
    obs_source_set_async_unbuffered(source, true);
    char *edid = obs_module_file("ripsaw-edid.bin");
    if (!edid) {
        blog(LOG_ERROR, "[obs-ripsaw] ripsaw-edid.bin not found in the plugin's Resources: run scripts/install-obs-plugin.sh");
        return s;
    }
    char tpath[1100];
    make_transcript_path(tpath, sizeof tpath);
    rs_session_config cfg = {edid, tpath, 0, 0, 0, NULL, NULL};
    rs_session_callbacks cb = {on_video, on_audio, on_state, on_log, s};
    s->session = rs_session_create(&cfg, &cb);
    bfree(edid);
    if (!s->session) {
        blog(LOG_ERROR, "[obs-ripsaw] session create failed (EDID not the verified Ripsaw image?)");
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
    pthread_mutex_destroy(&s->amu);
    if (s->screen_buf) bfree(s->screen_buf);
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
    const char *home = getenv("HOME");
    if (!home) return;
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/Library/Logs/obs-ripsaw", home);
    int n = rs_tr_cleanup(dir, "transcript-", RS_TRANSCRIPT_MAX_AGE_S, (long long)time(NULL));
    if (n > 0) blog(LOG_INFO, "[obs-ripsaw] deleted %d USB transcript file(s) older than 14 days from %s", n, dir);
}

bool obs_module_load(void)
{
    cleanup_transcripts();
    obs_register_source(&ripsaw_source_info);
    obs_frontend_add_event_callback(on_frontend_event, NULL);
    blog(LOG_INFO, "[obs-ripsaw] loaded (libripsaw, arm64)");
    return true;
}

void obs_module_unload(void)
{
    obs_frontend_remove_event_callback(on_frontend_event, NULL);
}
