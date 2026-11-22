/* ADV7511 pass-through bring-up and hot-plug supervision (see tx.h). */
#include "tx.h"

#include <string.h>
#include <time.h>

#include "batch.h"
#include "batch_t.h"
#include "ripsaw.h"

#define TX_ADDR 0x7A

static const uint8_t T2_T3[][2] = {
    {0xD5, 0x00},                             /* T2: clear black image */
    {0x15, 0x21}, {0x16, 0x30}, {0x48, 0x00}, /* T3: YCbCr 4:2:2 16-bit input, 8-bit, RGB out */
};

size_t rs_tx_bringup_len(void) { return RS_BATCH_T1_COUNT + sizeof T2_T3 / sizeof T2_T3[0]; }

int rs_tx_read_status(rs_transport *t, rs_tx_status *s)
{
    if (t == NULL || s == NULL) return RS_ERR_ARG;
    int r = rs_i2c_read8(t, TX_ADDR, 0x41, &s->power);
    if (r == RS_OK) r = rs_i2c_read8(t, TX_ADDR, 0x42, &s->status);
    return r;
}

static void add_write(rs_batch *b, uint8_t reg, uint8_t val)
{
    rs_step *sp = &b->step[b->n++];
    memset(sp, 0, sizeof *sp);
    sp->kind = RS_STEP_WRITE;
    sp->pkt[0] = 0x01; sp->pkt[1] = TX_ADDR >> 1; sp->pkt[2] = 0x01; sp->pkt[3] = reg; sp->pkt[4] = val;
    sp->len = 5;
}

int rs_tx_bringup(rs_transport *t, size_t *failed_write)
{
    if (t == NULL) return RS_ERR_ARG;
    uint8_t id1 = 0, id2 = 0;
    int r = rs_i2c_read8(t, TX_ADDR, 0xF5, &id1);
    if (r == RS_OK) r = rs_i2c_read8(t, TX_ADDR, 0xF6, &id2);
    if (r != RS_OK) return r;
    if (id1 != 0x75 || id2 != 0x11) return RS_ERR_STATE;
    rs_tx_status s;
    if ((r = rs_tx_read_status(t, &s)) != RS_OK) return r;
    if (!rs_tx_powered_down(&s) || !rs_tx_hpd(&s)) return RS_ERR_STATE;

    rs_batch b; /* on the caller's stack: no state shared between sessions */
    memset(&b, 0, sizeof b);
    if (rs_tx_bringup_len() > RS_BATCH_MAX) return RS_ERR_ARG;
    for (size_t i = 0; i < RS_BATCH_T1_COUNT; i++) add_write(&b, RS_BATCH_T1[i][0], RS_BATCH_T1[i][1]);
    for (size_t i = 0; i < sizeof T2_T3 / sizeof T2_T3[0]; i++) add_write(&b, T2_T3[i][0], T2_T3[i][1]);
    size_t failed = 0;
    r = rs_run_batch(t, &b, &failed);
    if (failed_write) *failed_write = failed;
    return r;
}

int rs_tx_poll(rs_transport *t, rs_tx_watch *w, int *did_bringup)
{
    if (did_bringup) *did_bringup = 0;
    if (t == NULL || w == NULL) return RS_ERR_ARG;
    w->polls++;
    rs_tx_status s;
    int r = rs_tx_read_status(t, &s);
    if (r != RS_OK) return r;
    if (!rs_tx_hpd(&s) || !rs_tx_powered_down(&s)) return RS_OK;
    if (did_bringup) *did_bringup = 1;
    r = rs_tx_bringup(t, NULL);
    if (r == RS_OK) r = rs_tx_enable_hdmi_audio(t, NULL);
    w->last_status = r;
    if (r == RS_OK) w->reinits++;
    else w->failures++;
    return r;
}

int rs_edid_cea_has_hdmi_vsdb(const uint8_t cea[128])
{
    if (cea == NULL || cea[0] != 0x02) return 0;
    unsigned end = cea[2];
    if (end < 4 || end > 127) end = 127;
    for (unsigned i = 4; i < end;) {
        unsigned tag = cea[i] >> 5, len = cea[i] & 0x1F;
        if (len == 0 || i + 1 + len > end) break;
        if (tag == 3 && len >= 3 && cea[i + 1] == 0x03 && cea[i + 2] == 0x0C && cea[i + 3] == 0x00) return 1;
        i += 1 + len;
    }
    return 0;
}

/* Batch T5: HDMI mode, audio input, audio InfoFrame / N-CTS / sample packets (driver order). */
static const uint8_t T5[][2] = {{0xAF, 0x06}, {0x0B, 0x8E}, {0x0C, 0xC4}, {0x44, 0x09}, {0x44, 0x49}, {0x44, 0x69}};

static int send_t5(rs_transport *t)
{
    rs_batch b;
    memset(&b, 0, sizeof b);
    for (size_t i = 0; i < sizeof T5 / sizeof T5[0]; i++) add_write(&b, T5[i][0], T5[i][1]);
    size_t failed = 0;
    return rs_run_batch(t, &b, &failed);
}

static void step_done(rs_tx_watch *w, int r, int audio)
{
    w->phase = 0;
    w->last_status = r;
    w->hdmi_audio = audio;
    if (r == RS_OK) w->reinits++;
    else w->failures++;
}

int rs_tx_poll_step(rs_transport *t, rs_tx_watch *w, int *event)
{
    if (event) *event = 0;
    if (t == NULL || w == NULL) return RS_ERR_ARG;
    int r = RS_OK;
    if (w->phase == 1) { /* one 0x96 read per call, like the blocking path's 100 ms pauses */
        uint8_t irq = 0;
        if ((r = rs_i2c_read8(t, TX_ADDR, 0x96, &irq)) != RS_OK) { step_done(w, r, 0); if (event) *event = 2; return r; }
        if (irq & 0x04) { w->phase = 2; w->cea_n = 0; }
        else if (--w->edid_checks == 0) { step_done(w, RS_OK, 0); if (event) *event = 2; } /* EDID not ready: stay in DVI */
        return RS_OK;
    }
    if (w->phase == 2) {
        for (unsigned k = 0; k < RS_TX_STEP_READS && w->cea_n < 128; k++, w->cea_n++)
            if ((r = rs_i2c_read8(t, 0x7E, (uint8_t)(0x80 + w->cea_n), &w->cea[w->cea_n])) != RS_OK) {
                step_done(w, r, 0);
                if (event) *event = 2;
                return r;
            }
        if (w->cea_n < 128) return RS_OK;
        int hdmi = rs_edid_cea_has_hdmi_vsdb(w->cea);
        r = hdmi ? send_t5(t) : RS_OK; /* DVI sink: no audio, keep DVI */
        step_done(w, r, hdmi && r == RS_OK);
        if (event) *event = 2;
        return r;
    }
    w->polls++;
    rs_tx_status st;
    if ((r = rs_tx_read_status(t, &st)) != RS_OK) return r;
    if (!rs_tx_hpd(&st) || !rs_tx_powered_down(&st)) return RS_OK;
    if (event) *event = 1;
    r = rs_tx_bringup(t, NULL);
    if (r != RS_OK) { w->last_status = r; w->failures++; return r; }
    w->phase = 1;
    w->edid_checks = 10;
    return RS_OK;
}

int rs_tx_enable_hdmi_audio(rs_transport *t, int *enabled)
{
    if (enabled) *enabled = 0;
    if (t == NULL) return RS_ERR_ARG;
    uint8_t irq = 0;
    int r = RS_OK;
    for (int k = 0; k < 10; k++) { /* sink EDID read by the TX: 0x96 bit 2 */
        if ((r = rs_i2c_read8(t, TX_ADDR, 0x96, &irq)) != RS_OK) return r;
        if (irq & 0x04) break;
        struct timespec ts = {0, 100000000L};
        nanosleep(&ts, NULL);
    }
    if (!(irq & 0x04)) return RS_OK; /* EDID not ready: stay in DVI */
    uint8_t cea[128];
    for (int i = 0; i < 128; i++)
        if ((r = rs_i2c_read8(t, 0x7E, (uint8_t)(0x80 + i), &cea[i])) != RS_OK) return r;
    if (!rs_edid_cea_has_hdmi_vsdb(cea)) return RS_OK; /* DVI sink: no audio, keep DVI */
    r = send_t5(t);
    if (r == RS_OK && enabled) *enabled = 1;
    return r;
}
