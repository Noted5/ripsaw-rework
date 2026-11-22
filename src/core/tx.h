/* ADV7511 HDMI transmitter (pass-through): approved bring-up T1 -> T2 -> T3 and
 * hot-plug supervision. A hot-plug drop resets the ADV7511 (docs/batches/T-hdmi-transmitter.md),
 * so the owner of the device calls rs_tx_poll() about once a second. */
#ifndef RS_TX_H
#define RS_TX_H
#include <stddef.h>
#include <stdint.h>

#include "transport.h"

typedef struct {
    uint8_t power;  /* main 0x41: bit 6 = powered down */
    uint8_t status; /* main 0x42: bit 6 = HPD, bit 5 = monitor sense */
} rs_tx_status;

static inline int rs_tx_powered_down(const rs_tx_status *s) { return (s->power & 0x40) != 0; }
static inline int rs_tx_hpd(const rs_tx_status *s) { return (s->status & 0x40) != 0; }

/* Reads 0x41 and 0x42 (read pattern R9). */
int rs_tx_read_status(rs_transport *t, rs_tx_status *s);

/* Number of writes in the bring-up (T1 + T2 + T3). */
size_t rs_tx_bringup_len(void);

/* Guard: chip ID 0xF5/0xF6 = 75 11, 0x41 bit 6 set (powered down), HPD high.
 * Then sends T1, T2, T3 in order and stops at the first failed write.
 * Returns RS_ERR_STATE (nothing sent) if the guard fails. */
int rs_tx_bringup(rs_transport *t, size_t *failed_write);

/* HDMI mode + pass-through audio (batch T5), only for an HDMI sink: waits for the sink EDID
 * (0x96 bit 2), reads the CEA extension from the TX EDID memory (R10) and looks for the HDMI
 * vendor block (OUI 00-0C-03). *enabled (optional) = 1 if T5 was sent, 0 if the sink is DVI-only
 * or its EDID is not ready. Call after rs_tx_bringup(). */
int rs_tx_enable_hdmi_audio(rs_transport *t, int *enabled);

/* Pure helper: does this 128-byte CEA extension block contain an HDMI vendor-specific block? */
int rs_edid_cea_has_hdmi_vsdb(const uint8_t cea[128]);

typedef struct {
    unsigned polls, reinits, failures;
    int last_status; /* status of the last bring-up attempt */
    /* rs_tx_poll_step only: HDMI-audio step after a re-init, done a little at a time */
    int phase;          /* 0 idle, 1 waiting for the sink EDID (0x96 bit 2), 2 reading the CEA block */
    unsigned edid_checks; /* 0x96 reads left before giving up (DVI) */
    unsigned cea_n;     /* CEA bytes read so far */
    uint8_t cea[128];
    int hdmi_audio;     /* result of the last finished step: 1 = T5 sent */
} rs_tx_watch;

/* One supervision step: read status; if HPD is high and the chip is powered down
 * (fresh power-up or reset by a hot-plug drop), run rs_tx_bringup().
 * *did_bringup (optional) is set to 1 when a bring-up was attempted. */
int rs_tx_poll(rs_transport *t, rs_tx_watch *w, int *did_bringup);

/* As rs_tx_poll followed by rs_tx_enable_hdmi_audio, but never blocks for long: the wait for the
 * sink EDID and the 128-byte CEA read are spread over later calls (at most RS_TX_STEP_READS reads
 * each), so a capture loop keeps taking frames. Sends exactly the same packets as the blocking path.
 * Call about once a second while idle and about every 100 ms while rs_tx_busy().
 * *event: 0 nothing, 1 the transmitter was re-initialised (audio step started),
 * 2 the audio step finished (w->hdmi_audio, w->last_status). */
#define RS_TX_STEP_READS 16
int rs_tx_poll_step(rs_transport *t, rs_tx_watch *w, int *event);
static inline int rs_tx_busy(const rs_tx_watch *w) { return w && w->phase != 0; }

#endif
