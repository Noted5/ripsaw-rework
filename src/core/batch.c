/* Batch builders. Each batch is pure data: building one sends nothing. */
#include "batch.h"

#include <string.h>

#include "cmd.h"
#include "ripsaw.h"

#include <time.h>

#define ADV_REP 0x64  /* repeater/KSV map */
#define ADV_EDID 0x6C /* EDID map */
#define PCA 0xE8
#define PCA_OUT0 0x02
#define PCA_HPD_BIT 0x04 /* port 0 pin 2 */

static int edid_valid(const uint8_t e[256])
{
    static const uint8_t hdr[8] = {0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00};
    if (memcmp(e, hdr, 8) != 0) return 0;
    if (e[126] != 1 || e[128] != 0x02) return 0; /* exactly one CEA-861 extension */
    for (int blk = 0; blk < 2; blk++) {
        unsigned sum = 0;
        for (int i = 0; i < 128; i++) sum += e[blk * 128 + i];
        if ((sum & 0xffu) != 0) return 0;
    }
    return 1;
}

int rs_edid_spa_location(const uint8_t e[256])
{
    if (e == NULL || e[128] != 0x02) return -1;
    const uint8_t *x = e + 128;
    unsigned dtd = x[2];
    if (dtd < 4 || dtd > 127) return -1;
    for (unsigned i = 4; i < dtd;) {
        unsigned tag = x[i] >> 5, len = x[i] & 0x1fu;
        if (i + 1 + len > dtd) return -1;
        if (tag == 3 && len >= 5 && x[i + 1] == 0x03 && x[i + 2] == 0x0c && x[i + 3] == 0x00)
            return (int)(128 + i + 4);
        i += 1 + len;
    }
    return -1;
}

static int add_write(rs_batch *b, uint8_t addr8, uint8_t reg, uint8_t val, const char *note)
{
    if (b->n >= RS_BATCH_MAX) return -1;
    rs_step *s = &b->step[b->n];
    memset(s, 0, sizeof *s);
    int n = rs_encode_i2c_write(addr8, reg, &val, 1, 0, s->pkt, sizeof s->pkt);
    if (n < 0) return -1;
    s->kind = RS_STEP_WRITE;
    s->len = (uint8_t)n;
    s->note = note;
    b->n++;
    return 0;
}

static int add_sleep(rs_batch *b, unsigned ms, const char *note)
{
    if (b->n >= RS_BATCH_MAX) return -1;
    rs_step *s = &b->step[b->n++];
    memset(s, 0, sizeof *s);
    s->kind = RS_STEP_SLEEP;
    s->ms = ms;
    s->note = note;
    return 0;
}

static int add_poll(rs_batch *b, uint8_t addr8, uint8_t reg, uint8_t mask, unsigned ms, const char *note)
{
    if (b->n >= RS_BATCH_MAX) return -1;
    rs_step *s = &b->step[b->n++];
    memset(s, 0, sizeof *s);
    s->kind = RS_STEP_POLL;
    s->addr8 = addr8;
    s->reg = reg;
    s->mask = mask;
    s->ms = ms;
    s->note = note;
    return 0;
}

int rs_build_edid_batch(const uint8_t edid[256], uint8_t pca_out0, rs_batch *b)
{
    if (edid == NULL || b == NULL || !edid_valid(edid)) return -1;
    if (pca_out0 & PCA_HPD_BIT) return -1; /* expects hot-plug pin low (its normal state) */
    int spa = rs_edid_spa_location(edid);
    if (spa < 0 || spa > 0xff) return -1;  /* SPA location MSB (0x77 bit 6) stays 0 */
    b->n = 0;
    int r = add_write(b, ADV_REP, 0x76, (uint8_t)spa, "repeater 0x76: SPA location (low byte)");
    for (int i = 0; i < 256 && r == 0; i++)
        r = add_write(b, ADV_EDID, (uint8_t)i, edid[i], "EDID RAM byte");
    if (r == 0) r = add_write(b, ADV_REP, 0x77, 0x01, "repeater 0x77: enable EDID on port A");
    if (r == 0) r = add_poll(b, ADV_REP, 0x7D, 0x01, 1000, "wait for EDID status port A");
    if (r == 0) r = add_write(b, PCA, PCA_OUT0, (uint8_t)(pca_out0 | PCA_HPD_BIT), "hot-plug pin 2 := 1");
    if (r == 0) r = add_sleep(b, 100, "hot-plug pulse width");
    if (r == 0) r = add_write(b, PCA, PCA_OUT0, pca_out0, "hot-plug pin 2 := 0");
    return r;
}

static void sleep_ms(unsigned ms)
{
    struct timespec ts = {(time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L};
    while (nanosleep(&ts, &ts) != 0) {
    }
}

static unsigned long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long)ts.tv_sec * 1000ul + (unsigned long)ts.tv_nsec / 1000000ul;
}

int rs_run_batch(rs_transport *t, const rs_batch *b, size_t *failed_step)
{
    if (t == NULL || b == NULL) return RS_ERR_ARG;
    for (size_t i = 0; i < b->n; i++) {
        const rs_step *s = &b->step[i];
        int r = RS_OK;
        if (s->kind == RS_STEP_WRITE) {
            size_t got = 0;
            r = t->bulk_out(t, 0x01, s->pkt, s->len, &got, 1000);
            if (r == RS_OK && got != s->len) r = RS_ERR_IO;
        } else if (s->kind == RS_STEP_SLEEP) {
            sleep_ms(s->ms);
        } else {
            unsigned long start = now_ms();
            for (;;) {
                uint8_t v = 0;
                r = rs_i2c_read8(t, s->addr8, s->reg, &v);
                if (r != RS_OK) break;
                if ((v & s->mask) == s->mask) break;
                if (now_ms() - start >= s->ms) { r = RS_ERR_TIMEOUT; break; }
                sleep_ms(1);
            }
        }
        if (r != RS_OK) {
            if (failed_step) *failed_step = i;
            return r;
        }
    }
    return RS_OK;
}
