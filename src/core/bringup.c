/* Full card bring-up (see bringup.h). Mirrors scripts/ripsaw-up.sh step for step. */
#include "bringup.h"

#include <CommonCrypto/CommonDigest.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "allowlist.h"
#include "batch.h"
#include "batch_g.h"
#include "batch_p.h"
#include "ripsaw.h"
#include "tx.h"

#define PCA 0xE8
#define GL730 0x94
#define CODEC 0x30

static void sleep_ms(unsigned ms)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

static void logf_(rs_log_fn log, void *ctx, const char *fmt, ...)
{
    if (!log) return;
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    log(ctx, line);
}

int rs_edid_verify(const uint8_t *edid, size_t len)
{
    if (edid == NULL || len != 256) return RS_ERR_ARG;
    unsigned char md[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(edid, (CC_LONG)len, md);
    char hex[2 * CC_SHA256_DIGEST_LENGTH + 1];
    for (int k = 0; k < CC_SHA256_DIGEST_LENGTH; k++) snprintf(hex + 2 * k, 3, "%02x", md[k]);
    return strcmp(hex, RS_RIPSAW_EDID_SHA256) == 0 ? RS_OK : RS_ERR_MISMATCH;
}

int rs_edid_load(const char *path, uint8_t edid[256])
{
    if (path == NULL || edid == NULL) return RS_ERR_ARG;
    FILE *f = fopen(path, "rb");
    if (!f) return RS_ERR_ARG;
    size_t got = fread(edid, 1, 256, f);
    int extra = fgetc(f);
    fclose(f);
    if (got != 256 || extra != EOF) return RS_ERR_ARG;
    return rs_edid_verify(edid, 256);
}

static int read2(rs_transport *t, uint8_t a, uint8_t r1, uint8_t *v1, uint8_t r2, uint8_t *v2)
{
    int r = rs_i2c_read8(t, a, r1, v1);
    return r == RS_OK ? rs_i2c_read8(t, a, r2, v2) : r;
}

static void add_w(rs_batch *b, uint8_t addr8, uint8_t reg, uint8_t val)
{
    rs_step *sp = &b->step[b->n++];
    memset(sp, 0, sizeof *sp);
    sp->kind = RS_STEP_WRITE;
    sp->pkt[0] = 0x01; sp->pkt[1] = addr8 >> 1; sp->pkt[2] = 0x01; sp->pkt[3] = reg; sp->pkt[4] = val;
    sp->len = 5;
}

static void add_sleep(rs_batch *b, unsigned ms)
{
    rs_step *sp = &b->step[b->n++];
    memset(sp, 0, sizeof *sp);
    sp->kind = RS_STEP_SLEEP;
    sp->ms = ms;
}

int rs_bu_release(rs_transport *t) { return rs_release_receiver_reset(t); }

int rs_bu_boardcfg(rs_transport *t)
{
    uint8_t o1 = 0, c1 = 0;
    int r = read2(t, PCA, 0x03, &o1, 0x07, &c1);
    if (r != RS_OK) return r;
    static rs_batch b;
    if (o1 != 0xCF || c1 != 0x89 || rs_build_v1_batch(o1, c1, &b) != 0) return RS_ERR_STATE;
    size_t failed = 0;
    return rs_run_batch(t, &b, &failed);
}

int rs_bu_rxreset(rs_transport *t)
{
    int r = rs_pulse_receiver_reset(t);
    if (r != RS_OK) return r;
    sleep_ms(50);
    uint8_t id = 0;
    r = rs_adv7604_read_id(t, &id);
    if (r != RS_OK) return r;
    return id == 0x68 ? RS_OK : RS_ERR_STATE;
}

int rs_bu_edid(rs_transport *t, const uint8_t edid[256])
{
    if (rs_edid_verify(edid, 256) != RS_OK) return RS_ERR_MISMATCH;
    uint8_t cfg = 0, out = 0, r77 = 0;
    int r = read2(t, PCA, 0x06, &cfg, 0x02, &out);
    if (r == RS_OK) r = rs_i2c_read8(t, 0x64, 0x77, &r77);
    if (r != RS_OK) return r;
    static rs_batch b;
    if (cfg != 0x00 || r77 != 0x00 || rs_build_edid_batch(edid, out, &b) != 0) return RS_ERR_STATE;
    rs_allowlist_set_edid(edid);
    size_t failed = 0;
    r = rs_run_batch(t, &b, &failed);
    rs_allowlist_set_edid(NULL);
    if (r != RS_OK) return r;
    for (int k = 0; k < 256; k++) { /* readback */
        uint8_t v = 0;
        if ((r = rs_i2c_read8(t, 0x6C, (uint8_t)k, &v)) != RS_OK) return r;
        if (v != edid[k]) return RS_ERR_MISMATCH;
    }
    return RS_OK;
}

int rs_bu_rxpower(rs_transport *t)
{
    static rs_regval regs[128];
    int nr = rs_rmw_registers(RS_BATCH_P, RS_BATCH_P_COUNT, regs, 128);
    if (nr < 0) return RS_ERR_ARG;
    int r = RS_OK;
    for (int k = 0; k < nr && r == RS_OK; k++) r = rs_i2c_read8(t, regs[k].addr8, regs[k].reg, &regs[k].value);
    if (r != RS_OK) return r;
    static rs_batch b;
    if (rs_plan_rmw(RS_BATCH_P, RS_BATCH_P_COUNT, regs, (size_t)nr, &b) != 0) return RS_ERR_ARG;
    int ok = (size_t)nr == RS_BATCH_P_EXPECTED_INIT_COUNT && b.n == RS_BATCH_P_APPROVED_COUNT;
    for (int k = 0; ok && k < nr; k++)
        ok = regs[k].addr8 == RS_BATCH_P_EXPECTED_INIT[k].addr8 && regs[k].reg == RS_BATCH_P_EXPECTED_INIT[k].reg &&
             regs[k].value == RS_BATCH_P_EXPECTED_INIT[k].value;
    for (size_t k = 0; ok && k < b.n; k++) ok = memcmp(b.step[k].pkt, RS_BATCH_P_APPROVED[k], 5) == 0;
    if (!ok) return RS_ERR_STATE;
    size_t failed = 0;
    return rs_run_batch(t, &b, &failed);
}

int rs_bu_vxmode(rs_transport *t)
{
    uint8_t o0 = 0, c0 = 0, v8a = 0, v0d = 0;
    int r = read2(t, PCA, 0x02, &o0, 0x06, &c0);
    if (r == RS_OK) r = read2(t, CODEC, 0x8A, &v8a, 0x0D, &v0d);
    if (r != RS_OK) return r;
    static rs_batch b;
    if (o0 != 0x72 || c0 != 0x00 || v8a != 0x00 || v0d != 0x00 || rs_build_v2_batch(o0, v8a, v0d, &b) != 0) return RS_ERR_STATE;
    size_t failed = 0;
    return rs_run_batch(t, &b, &failed);
}

int rs_bu_audiofmt(rs_transport *t)
{
    uint8_t ver = 0;
    int r = rs_fpga_read_version(t, &ver);
    if (r != RS_OK) return r;
    if (ver != 0x64) return RS_ERR_STATE;
    return rs_i2c_write8(t, 0x20, 0x07, 0x0F);
}

int rs_bu_glreset(rs_transport *t)
{
    uint8_t o1 = 0, c1 = 0, probe = 0;
    int r = read2(t, PCA, 0x03, &o1, 0x07, &c1);
    if (r != RS_OK) return r;
    if (o1 != 0x4F || c1 != 0x09) return RS_ERR_STATE;
    static rs_batch b;
    memset(&b, 0, sizeof b);
    add_w(&b, PCA, 0x03, 0xCF); add_sleep(&b, 5);
    add_w(&b, PCA, 0x03, 0x4F); add_sleep(&b, 5);
    add_w(&b, PCA, 0x03, 0xCF);
    size_t failed = 0;
    if ((r = rs_run_batch(t, &b, &failed)) != RS_OK) return r;
    sleep_ms(10);
    return rs_i2c_read8(t, GL730, 0x00, &probe);
}

static int gl_guard(rs_transport *t)
{
    uint8_t o1 = 0, probe = 0;
    int r = rs_i2c_read8(t, PCA, 0x03, &o1);
    if (r == RS_OK) r = rs_i2c_read8(t, GL730, 0x00, &probe);
    if (r != RS_OK) return r;
    return o1 == 0xCF ? RS_OK : RS_ERR_STATE;
}

static int gl_table(rs_transport *t, const uint8_t (*tab)[2], size_t n)
{
    int r = gl_guard(t);
    if (r != RS_OK) return r;
    static rs_batch b;
    memset(&b, 0, sizeof b);
    for (size_t k = 0; k < n && b.n < RS_BATCH_MAX; k++) add_w(&b, GL730, tab[k][0], tab[k][1]);
    if (b.n != n) return RS_ERR_ARG;
    size_t failed = 0;
    return rs_run_batch(t, &b, &failed);
}

int rs_bu_glinit(rs_transport *t) { return gl_table(t, RS_BATCH_G2, RS_BATCH_G2_COUNT); }
int rs_bu_glvol(rs_transport *t) { return gl_table(t, RS_BATCH_G3, RS_BATCH_G3_COUNT); }

int rs_bu_codecinit(rs_transport *t)
{
    uint8_t o0 = 0, r3 = 0;
    int r = rs_i2c_read8(t, PCA, 0x02, &o0);
    if (r == RS_OK) r = rs_i2c_read8(t, CODEC, 0x03, &r3);
    if (r != RS_OK) return r;
    if (o0 != 0x72 || r3 != 0x10) return RS_ERR_STATE;
    static const uint8_t cw[][2] = {{0x03, 0x91}, {0x04, 0x10}, {0x05, 0x00}, {0x06, 0x00}, {0x0B, 0x01}, {0x08, 0xC0},
                                    {0x09, 0x30}, {0x0C, 0x00}, {0x15, 0x78}, {0x18, 0x78}, {0x0F, 0x0D}, {0x16, 0x1C},
                                    {0x10, 0x0D}, {0x13, 0x1C}, {0x0F, 0x0D}, {0x10, 0x0D}};
    static rs_batch b;
    memset(&b, 0, sizeof b);
    static const uint8_t pin[3] = {0x72, 0x52, 0x72}; /* codec reset: P0 pin 5 1, 0, 1 */
    for (int k = 0; k < 3; k++) { add_w(&b, PCA, 0x02, pin[k]); add_sleep(&b, 10); }
    for (size_t k = 0; k < sizeof cw / sizeof cw[0]; k++) add_w(&b, CODEC, cw[k][0], cw[k][1]);
    size_t failed = 0;
    return rs_run_batch(t, &b, &failed);
}

int rs_bu_audiomux(rs_transport *t)
{
    uint8_t o0 = 0, c0 = 0xFF;
    int r = read2(t, PCA, 0x02, &o0, 0x06, &c0);
    if (r != RS_OK) return r;
    if (o0 != 0x72 || c0 != 0x00) return RS_ERR_STATE;
    return rs_i2c_write8(t, PCA, 0x02, 0x71);
}

#define STEP(name, call)                                                                       \
    do {                                                                                       \
        int sr_ = (call);                                                                      \
        logf_(log, log_ctx, "%-10s %s", name, rs_status_name(sr_));                            \
        if (sr_ != RS_OK) return sr_;                                                          \
    } while (0)

int rs_bringup(rs_transport *t, const uint8_t edid[256], rs_log_fn log, void *log_ctx, rs_bringup_report *rep)
{
    rs_bringup_report dummy;
    if (!rep) rep = &dummy;
    memset(rep, 0, sizeof *rep);
    if (t == NULL || edid == NULL) return RS_ERR_ARG;
    uint8_t o0 = 0, o1 = 0, c1 = 0;
    int r = rs_i2c_read8(t, PCA, 0x02, &o0);
    if (r == RS_OK) r = read2(t, PCA, 0x03, &o1, 0x07, &c1);
    if (r != RS_OK) return r;
    logf_(log, log_ctx, "state: PCA out0=0x%02X out1=0x%02X cfg1=0x%02X", o0, o1, c1);

    /* ---- 1. video ---- */
    if (o0 == 0x31 && o1 == 0xCF && c1 == 0x89) {
        logf_(log, log_ctx, "video: power-on state, bringing up");
        STEP("release", rs_bu_release(t));
        STEP("boardcfg", rs_bu_boardcfg(t));
        STEP("rxreset", rs_bu_rxreset(t));
        STEP("edid", rs_bu_edid(t, edid));
        STEP("rxpower", rs_bu_rxpower(t));
        STEP("vxmode", rs_bu_vxmode(t));
        rep->video_steps = 6;
        if ((r = rs_i2c_read8(t, PCA, 0x03, &o1)) != RS_OK) return r;
    } else if ((o0 == 0x72 || o0 == 0x71) && c1 == 0x09 && (o1 == 0x4F || o1 == 0xCF)) {
        uint8_t rep7d = 0, pwr = 0;
        r = rs_i2c_read8(t, 0x64, 0x7D, &rep7d);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x40, 0x0C, &pwr);
        if (r != RS_OK) return r;
        if (rep7d != 0x01 || pwr != 0x42) {
            logf_(log, log_ctx, "partly up (EDID 0x%02X, receiver power 0x%02X): replug the card", rep7d, pwr);
            return RS_ERR_STATE;
        }
        logf_(log, log_ctx, "video: already up");
    } else {
        logf_(log, log_ctx, "unknown state: replug the card for a clean power-on");
        return RS_ERR_STATE;
    }

    /* ---- 2. audio ---- */
    uint8_t v = 0;
    if ((r = rs_i2c_read8(t, 0x20, 0x07, &v)) != RS_OK) return r;
    if (v != 0x0F) { STEP("audiofmt", rs_bu_audiofmt(t)); rep->audio_steps++; }
    if (o1 == 0x4F) { STEP("glreset", rs_bu_glreset(t)); rep->audio_steps++; }
    if ((r = rs_i2c_read8(t, GL730, 0x47, &v)) != RS_OK) return r;
    if (v == 0x3F) { STEP("glinit", rs_bu_glinit(t)); STEP("glvol", rs_bu_glvol(t)); rep->audio_steps += 2; }
    else if (v == 0x01) { STEP("glvol", rs_bu_glvol(t)); rep->audio_steps++; }
    else if (v != 0x00) logf_(log, log_ctx, "audio: unexpected GL730 reg 0x47 = 0x%02X, mixer left alone", v);
    if ((r = rs_i2c_read8(t, CODEC, 0x03, &v)) != RS_OK) return r;
    if ((r = rs_i2c_read8(t, PCA, 0x02, &o0)) != RS_OK) return r;
    if (v == 0x10 && o0 == 0x72) { STEP("codecinit", rs_bu_codecinit(t)); rep->audio_steps++; }
    else if (v != 0x91) logf_(log, log_ctx, "audio: codec reg 3 = 0x%02X with P0 0x%02X, codec left alone", v, o0);
    if ((r = rs_i2c_read8(t, PCA, 0x02, &o0)) != RS_OK) return r;
    if (o0 == 0x72) { STEP("audiomux", rs_bu_audiomux(t)); rep->audio_steps++; }
    else if (o0 != 0x71) logf_(log, log_ctx, "audio: unexpected P0 = 0x%02X, source left alone", o0);

    /* ---- 3. pass-through ---- */
    rs_tx_status ts;
    if ((r = rs_tx_read_status(t, &ts)) != RS_OK) return r;
    if (!rs_tx_hpd(&ts)) { logf_(log, log_ctx, "pass-through: no monitor on HDMI OUT"); return RS_OK; }
    int need_audio = 0;
    if (rs_tx_powered_down(&ts)) {
        size_t failed = 0;
        STEP("txup", rs_tx_bringup(t, &failed));
        rep->tx_up = 1;
        need_audio = 1;
    } else {
        uint8_t af = 0;
        if ((r = rs_i2c_read8(t, 0x7A, 0xAF, &af)) != RS_OK) return r;
        need_audio = !(af & 0x02);
    }
    if (need_audio) {
        int en = 0;
        STEP("txaudio", rs_tx_enable_hdmi_audio(t, &en));
        rep->tx_hdmi_audio = en;
        logf_(log, log_ctx, "pass-through: %s", en ? "HDMI mode + audio" : "DVI (sink without HDMI block or EDID not ready)");
    }
    return RS_OK;
}
