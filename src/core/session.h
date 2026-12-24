/* libripsaw session: open the card, bring it up, stream, deliver video and audio through
 * callbacks, supervise the HDMI pass-through, and recover after errors or an unplug.
 *
 * State machine: IDLE -> INIT -> STREAMING -> (ERROR -> RECOVERING -> INIT ...) ; stop -> IDLE.
 * HDCP-encrypted input -> PROTECTED: the card's pictures and audio are never delivered, only a
 * generated "protected content" frame (project rule). Checked before streaming and every 100 ms.
 * No UI dependencies. Callbacks run on library threads and must return quickly. */
#ifndef RS_SESSION_H
#define RS_SESSION_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef enum {
    RS_STATE_IDLE = 0,
    RS_STATE_INIT,       /* opening the device and running the bring-up */
    RS_STATE_STREAMING,  /* frames are flowing */
    RS_STATE_ERROR,      /* last attempt failed; see the status passed to on_state */
    RS_STATE_RECOVERING, /* waiting before the next attempt */
    RS_STATE_PROTECTED,  /* input is HDCP-encrypted: only a "protected content" frame is delivered */
} rs_state;

const char *rs_state_name(rs_state s);

/* Why there is (or is not) a picture: lets a host show the matching status screen (screens.h). */
typedef enum {
    RS_INPUT_UNKNOWN = 0,  /* starting, or not determined yet */
    RS_INPUT_OK,           /* streaming */
    RS_INPUT_NO_SIGNAL,    /* receiver not locked: no cable, source off */
    RS_INPUT_OUT_OF_RANGE, /* locked, but a mode the card cannot capture (detail: the mode) */
    RS_INPUT_PROTECTED,    /* HDCP-encrypted input */
    RS_INPUT_NO_DEVICE,    /* card not found on USB */
} rs_input;

typedef struct {
    const uint8_t *data; /* packed UYVY 4:2:2, width * 2 bytes per line, valid during the callback */
    size_t len;
    unsigned width, height;
    uint64_t t_ns; /* monotonic time the frame was completed */
    uint8_t id;    /* card frame id (1..255) */
    uint64_t t_start_ns; /* monotonic time the frame's first bytes arrived (= t_ns for generated frames) */
} rs_video_frame;

typedef struct {
    const int16_t *pcm; /* interleaved stereo, valid during the callback */
    size_t frames;      /* sample frames (each = channels samples) */
    unsigned rate, channels;
    uint64_t t_ns; /* monotonic time of the last sample's arrival */
} rs_audio_buffer;

typedef struct {
    void (*on_video)(void *ctx, const rs_video_frame *f);
    void (*on_audio)(void *ctx, const rs_audio_buffer *a);
    void (*on_state)(void *ctx, rs_state s, int status, const char *detail);
    void (*on_log)(void *ctx, const char *line);
    void *ctx;
} rs_session_callbacks;

typedef struct {
    const char *edid_path;       /* verified Razer EDID file (required unless edid_rework is set) */
    const char *transcript_path; /* USB transcript file (NULL: a default in the log folder, platform.h) */
    unsigned retry_ms;           /* delay between recovery attempts (0: 2000 ms) */
    int no_tx_watch;             /* 1: do not supervise the pass-through */
    int no_led;                  /* 1: leave the card's LED alone (batch L2 scheme otherwise) */
    /* Optional (tests): opens the transport instead of rs_usb_open. Returns NULL and sets *status
     * (RS_ERR_NO_DEVICE when there is no card) on failure. */
    struct rs_transport *(*open_transport)(void *ctx, FILE *transcript, int *status);
    void *open_ctx;
    int edid_rework;             /* 1: load the "Ripsaw rework" EDID (edid.h); edid_path may then be NULL */
} rs_session_config;

typedef struct {
    uint64_t frames, frames_rejected, ring_drops, id_gaps;
    uint64_t audio_frames;
    uint64_t usb_ok, usb_timeouts, usb_errors;
    uint64_t starts, recoveries, tx_reinits;
    uint64_t protected_events;
    uint64_t quick_restarts;                            /* stalls restarted in place (no USB reopen) */
    uint64_t rej_block16k, rej_lines, rej_other, rej_long; /* rejected units by size (see rs_classify_fill) */
    uint64_t gaps_100ms;                                /* pauses of 100 ms or more between frames that ended without a restart */
    uint64_t gap_max_ms;                                /* longest such pause, ms */
} rs_session_counters;

typedef struct rs_session rs_session;

rs_session *rs_session_create(const rs_session_config *cfg, const rs_session_callbacks *cb);
/* Starts the worker thread; returns at once. The state callback reports progress. */
int rs_session_start(rs_session *s);
/* Stops streaming (sends the approved stop sequence if the device is open) and joins threads. */
void rs_session_stop(rs_session *s);
void rs_session_destroy(rs_session *s);
rs_state rs_session_state(rs_session *s);
void rs_session_get_counters(rs_session *s, rs_session_counters *c);
/* One line for a host UI, e.g. "1920x1080 59.94p, 48 kHz stereo, USB 5 Gb/s, 0.5 missing frames/min,
 * 2 restarts". Any thread. */
void rs_session_describe(rs_session *s, char *out, size_t cap);
/* Last known input condition; detail (may be NULL) receives e.g. "Input: 1920x1080i 60 Hz". Any thread. */
rs_input rs_session_input(rs_session *s, char *detail, size_t cap);
/* Runtime options (any thread): LED status display on/off (off = LED dark), pass-through supervision on/off. */
void rs_session_set_led_enabled(rs_session *s, int on);
/* LED when the session stops (host quits): on = off (preset "off", batch L2); default = steady red like power-on. */
void rs_session_set_led_off_on_stop(rs_session *s, int on);
/* LED brightness 0..100 % (batch L3, default 100 = the driver's exact presets). Applied within 100 ms while
 * capturing, otherwise at the next LED change. Any thread. */
void rs_session_set_led_brightness(rs_session *s, int pct);
void rs_session_set_tx_watch(rs_session *s, int on);
/* EDID for the next time the card is brought up (it is written only while the card's video is
 * down, so a change applies after the card is replugged). rework 0 needs the Razer file from
 * the config. Returns RS_OK or RS_ERR_STATE (no Razer image loaded). */
int rs_session_set_edid(rs_session *s, int rework);
/* Rate of the picture being captured now: returns 1 and sets fps/ntsc while streaming, else 0. */
int rs_session_input_rate(rs_session *s, unsigned *fps, int *ntsc);
/* EDID found on the card at the last bring-up (rs_edid_kind from edid.h; 0 before the first). */
int rs_session_edid_active(rs_session *s);
/* Card picture adjustment (batch S1): brightness -128..127 (0), contrast and saturation 0..255 (128).
 * Applied by the worker within 100 ms and again after every bring-up. Any thread. */
void rs_session_set_picture(rs_session *s, int brightness, int contrast, int saturation);
/* Console (HDMI) volume (batch V2): capture (USB) and pass-through (HDMI OUT), 0..100 % (100 = full level).
 * Applied within 100 ms and after every bring-up. Any thread. */
void rs_session_set_volume(rs_session *s, int capture_pct, int passthrough_pct);
/* Volume of the card's 3.5 mm input (batch V1), same scale and timing. Any thread. */
void rs_session_set_aux_volume(rs_session *s, int capture_pct, int passthrough_pct);
/* Host activity shown on the card's LED: RS_ACT_RECORDING | RS_ACT_STREAMING (led.h). Any thread. */
void rs_session_set_activity(rs_session *s, int activity);

#endif
