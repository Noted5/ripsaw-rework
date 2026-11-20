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
#include "session.h"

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
};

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
                 "usb_ok %llu usb_timeouts %llu usb_errors %llu starts %llu recoveries %llu protected %llu tx_reinits %llu",
                 f->width, f->height, (unsigned long long)c.frames, (unsigned long long)c.frames_rejected,
                 (unsigned long long)c.ring_drops, (unsigned long long)c.id_gaps, (unsigned long long)c.audio_frames,
                 (unsigned long long)c.usb_ok, (unsigned long long)c.usb_timeouts, (unsigned long long)c.usb_errors,
                 (unsigned long long)c.starts, (unsigned long long)c.recoveries, (unsigned long long)c.protected_events,
                 (unsigned long long)c.tx_reinits);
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
}

static void on_audio(void *ctx, const rs_audio_buffer *a)
{
    struct ripsaw_src *s = ctx;
    struct obs_source_audio au;
    memset(&au, 0, sizeof au);
    au.data[0] = (const uint8_t *)a->pcm;
    au.frames = (uint32_t)a->frames;
    au.speakers = SPEAKERS_STEREO;
    au.format = AUDIO_FORMAT_16BIT;
    au.samples_per_sec = a->rate;
    /* timestamp of the first sample: now minus the buffer's duration */
    uint64_t dur = (uint64_t)a->frames * 1000000000ull / a->rate;
    uint64_t now = os_gettime_ns();
    au.timestamp = now > dur ? now - dur : now;
    obs_source_output_audio(s->source, &au);
}

static void on_state(void *ctx, rs_state st, int status, const char *detail)
{
    struct ripsaw_src *s = ctx;
    os_atomic_set_long(&s->state, (long)st);
    blog(st == RS_STATE_ERROR ? LOG_WARNING : LOG_INFO, "[obs-ripsaw] state %s (%d) %s", rs_state_name(st), status,
         detail ? detail : "");
    if (st != RS_STATE_STREAMING) obs_source_output_video2(s->source, NULL); /* blank while not streaming */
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
    apply_color(s, settings);
    /* capture card: show each frame as soon as it arrives instead of buffering for smooth timing (lower latency) */
    obs_source_set_async_unbuffered(source, true);
    char *edid = obs_module_file("ripsaw-edid.bin");
    if (!edid) {
        blog(LOG_ERROR, "[obs-ripsaw] ripsaw-edid.bin not found in the plugin's Resources: run scripts/install-obs-plugin.sh");
        return s;
    }
    char tpath[1100];
    make_transcript_path(tpath, sizeof tpath);
    rs_session_config cfg = {edid, tpath, 0, 0, 0};
    rs_session_callbacks cb = {on_video, on_audio, on_state, on_log, s};
    s->session = rs_session_create(&cfg, &cb);
    bfree(edid);
    if (!s->session) {
        blog(LOG_ERROR, "[obs-ripsaw] session create failed (EDID not the verified Ripsaw image?)");
        return s;
    }
    blog(LOG_INFO, "[obs-ripsaw] USB transcript: %s", tpath);
    register_session(s->session, 1);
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
    bfree(s);
}

static void ripsaw_update(void *data, obs_data_t *settings)
{
    apply_color((struct ripsaw_src *)data, settings);
}

static void ripsaw_defaults(obs_data_t *settings)
{
    obs_data_set_default_int(settings, "color_range", 1); /* measured: the card outputs BT.709 full range (docs/test-report.md) */
    obs_data_set_default_int(settings, "color_space", 709);
}

static obs_properties_t *ripsaw_properties(void *data)
{
    (void)data;
    obs_properties_t *props = obs_properties_create();
    obs_property_t *r = obs_properties_add_list(props, "color_range", obs_module_text("ColorRange"), OBS_COMBO_TYPE_LIST,
                                                OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(r, obs_module_text("ColorRange.Partial"), 0);
    obs_property_list_add_int(r, obs_module_text("ColorRange.Full"), 1);
    obs_property_t *c = obs_properties_add_list(props, "color_space", obs_module_text("ColorSpace"), OBS_COMBO_TYPE_LIST,
                                                OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(c, "BT.709", 709);
    obs_property_list_add_int(c, "BT.601", 601);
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
    .icon_type = OBS_ICON_TYPE_CAMERA,
};

bool obs_module_load(void)
{
    obs_register_source(&ripsaw_source_info);
    obs_frontend_add_event_callback(on_frontend_event, NULL);
    blog(LOG_INFO, "[obs-ripsaw] loaded (libripsaw, arm64)");
    return true;
}

void obs_module_unload(void)
{
    obs_frontend_remove_event_callback(on_frontend_event, NULL);
}
