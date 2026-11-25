/* Full card bring-up (the C version of scripts/ripsaw-up.sh): video, audio, pass-through.
 * Every step is an approved batch with its own guard and runs only when it is still
 * needed, so calling rs_bringup() on a card that is already up sends nothing but reads.
 * No UI dependencies. */
#ifndef RS_BRINGUP_H
#define RS_BRINGUP_H
#include <stddef.h>
#include <stdint.h>

#include "transport.h"

#define RS_RIPSAW_EDID_SHA256 "e01e7501a633651b6a0fbc865ca1a128c55685ccc2572c38aa498b14502fab6b"

/* Log sink for progress lines (may be NULL). */
typedef void (*rs_log_fn)(void *ctx, const char *line);

typedef struct {
    int video_steps;   /* video steps sent (0 if video was already up) */
    int audio_steps;   /* audio steps sent */
    int tx_up;         /* pass-through transmitter brought up now */
    int tx_hdmi_audio; /* HDMI mode + audio enabled now */
} rs_bringup_report;

/* Checks a 256-byte EDID image against the pinned SHA-256 values: the verified Razer image or
 * "Ripsaw rework" (edid.h). Batch E writes nothing else. */
int rs_edid_verify(const uint8_t *edid, size_t len);

/* Loads and verifies the EDID file. Returns RS_OK, or RS_ERR_ARG / RS_ERR_MISMATCH. */
int rs_edid_load(const char *path, uint8_t edid[256]);

/* Individual guarded steps (each returns RS_ERR_STATE without sending if its guard fails). */
int rs_bu_release(rs_transport *t);                          /* W1/W2 */
int rs_bu_boardcfg(rs_transport *t);                         /* V1 */
int rs_bu_rxreset(rs_transport *t);                          /* W3-W5 */
int rs_bu_edid(rs_transport *t, const uint8_t edid[256]);    /* E (+ readback) */
int rs_bu_rxpower(rs_transport *t);                          /* P */
int rs_bu_vxmode(rs_transport *t);                           /* V2 */
int rs_bu_audiofmt(rs_transport *t);                         /* A */
int rs_bu_glreset(rs_transport *t);                          /* G1 */
int rs_bu_glinit(rs_transport *t);                           /* G2 */
int rs_bu_glvol(rs_transport *t);                            /* G3 */
int rs_bu_codecinit(rs_transport *t);                        /* C1 */
int rs_bu_audiomux(rs_transport *t);                         /* M1 */

/* The whole sequence. Returns RS_OK when the card is up (video + audio; pass-through
 * too if a monitor is connected), RS_ERR_STATE if the card is in a state that needs a
 * replug (partly configured in an unknown way). */
int rs_bringup(rs_transport *t, const uint8_t edid[256], rs_log_fn log, void *log_ctx, rs_bringup_report *rep);

#endif
