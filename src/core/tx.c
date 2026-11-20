/* ADV7511 pass-through bring-up and hot-plug supervision (see tx.h). */
#include "tx.h"

#include <string.h>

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

    static rs_batch b; /* single owner thread per device */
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
    w->last_status = r;
    if (r == RS_OK) w->reinits++;
    else w->failures++;
    return r;
}
