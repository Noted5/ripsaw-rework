/* High-level operations. */
#include <math.h>
#include "ripsaw.h"

#include "cmd.h"

#include <time.h>

#define RS_REPLY_CAP 1024 /* one full packet: a long reply is data, not an overflow */
#define RS_CMD_TIMEOUT_MS 1000

/* One-byte I2C register read on bus 0. The packet must be on the allowlist,
 * or the real transport refuses it. */
int rs_i2c_read8(rs_transport *t, uint8_t addr8, uint8_t reg, uint8_t *value)
{
    return rs_i2c_read8_bus(t, addr8, reg, 0, value);
}

#define RS_DRAIN_TIMEOUT_MS 100 /* wait for a late reply before the next command */
#define RS_DRAIN_MAX 8           /* stale replies discarded at most per drain */

/* After a timed-out read: read EP 0x81 (IN only, nothing is sent to the card) until it stays empty,
 * discarding what arrives. Every read is logged by the transport like any other. */
static int drain_stale_replies(rs_transport *t)
{
    uint8_t junk[RS_REPLY_CAP];
    for (int k = 0; k < RS_DRAIN_MAX; k++) {
        size_t got = 0;
        int r = t->bulk_in(t, RS_EP_CMD_IN, junk, sizeof junk, &got, RS_DRAIN_TIMEOUT_MS);
        if (r == RS_ERR_TIMEOUT) { t->cmd_reply_stale = 0; return RS_OK; } /* empty: back in step */
        if (r != RS_OK) return r;
    }
    return RS_ERR_STATE; /* replies keep coming: do not guess which one is ours */
}

int rs_i2c_read8_bus(rs_transport *t, uint8_t addr8, uint8_t reg, unsigned bus, uint8_t *value)
{
    if (t == NULL || value == NULL) return RS_ERR_ARG;
    uint8_t pkt[8], reply[RS_REPLY_CAP];
    int n = rs_encode_i2c_read(addr8, &reg, 1, 1, bus, pkt, sizeof pkt);
    if (n < 0) return RS_ERR_ARG;
    int r;
    if (t->cmd_reply_stale && (r = drain_stale_replies(t)) != RS_OK) return r;
    size_t got = 0;
    r = t->bulk_out(t, RS_EP_CMD_OUT, pkt, (size_t)n, &got, RS_CMD_TIMEOUT_MS);
    if (r != RS_OK) return r;
    if (got != (size_t)n) return RS_ERR_IO;
    r = t->bulk_in(t, RS_EP_CMD_IN, reply, sizeof reply, &got, RS_CMD_TIMEOUT_MS);
    if (r == RS_ERR_TIMEOUT) t->cmd_reply_stale = 1;
    if (r != RS_OK) return r;
    if (got < 1) return RS_ERR_IO;
    *value = reply[0];
    return RS_OK;
}

int rs_fpga_read_version(rs_transport *t, uint8_t *version)
{
    return rs_i2c_read8(t, RS_FPGA_I2C_ADDR, 0x00, version);
}

int rs_adv7604_read_id(rs_transport *t, uint8_t *value)
{
    return rs_i2c_read8(t, RS_ADV7604_IO_ADDR, 0xFB, value);
}

static int i2c_write8(rs_transport *t, uint8_t addr8, uint8_t reg, uint8_t value)
{
    uint8_t pkt[8];
    int n = rs_encode_i2c_write(addr8, reg, &value, 1, 0, pkt, sizeof pkt);
    if (n < 0) return RS_ERR_ARG;
    size_t got = 0;
    int r = t->bulk_out(t, RS_EP_CMD_OUT, pkt, (size_t)n, &got, RS_CMD_TIMEOUT_MS);
    if (r != RS_OK) return r;
    return got == (size_t)n ? RS_OK : RS_ERR_IO;
}

int rs_i2c_write8(rs_transport *t, uint8_t addr8, uint8_t reg, uint8_t value) { return i2c_write8(t, addr8, reg, value); }

#define RS_PCA9539A_ADDR 0xE8
#define RS_PCA_OUT0 0x02
#define RS_PCA_CFG0 0x06

int rs_release_receiver_reset(rs_transport *t)
{
    if (t == NULL) return RS_ERR_ARG;
    uint8_t cfg = 0, out = 0;
    int r = rs_i2c_read8(t, RS_PCA9539A_ADDR, RS_PCA_CFG0, &cfg);
    if (r != RS_OK) return r;
    if (cfg != 0x00) return RS_ERR_STATE; /* pins must already be outputs */
    r = rs_i2c_read8(t, RS_PCA9539A_ADDR, RS_PCA_OUT0, &out);
    if (r != RS_OK) return r;
    if (out != 0x31) return RS_ERR_STATE; /* W1/W2 were computed for 0x31 */
    r = i2c_write8(t, RS_PCA9539A_ADDR, RS_PCA_OUT0, 0x33); /* W1: pin 1 := 1 */
    if (r != RS_OK) return r;
    r = i2c_write8(t, RS_PCA9539A_ADDR, RS_PCA_OUT0, 0x32); /* W2: pin 0 := 0 */
    if (r != RS_OK) return r;
    r = rs_i2c_read8(t, RS_PCA9539A_ADDR, RS_PCA_OUT0, &out);
    if (r != RS_OK) return r;
    return out == 0x32 ? RS_OK : RS_ERR_STATE;
}

static void sleep_ms(unsigned ms)
{
    struct timespec ts = {(time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L};
    while (nanosleep(&ts, &ts) != 0) {
    }
}

int rs_pulse_receiver_reset(rs_transport *t)
{
    if (t == NULL) return RS_ERR_ARG;
    uint8_t cfg = 0, out = 0;
    int r = rs_i2c_read8(t, RS_PCA9539A_ADDR, RS_PCA_CFG0, &cfg);
    if (r != RS_OK) return r;
    if (cfg != 0x00) return RS_ERR_STATE;
    r = rs_i2c_read8(t, RS_PCA9539A_ADDR, RS_PCA_OUT0, &out);
    if (r != RS_OK) return r;
    if (out != 0x32) return RS_ERR_STATE; /* W3-W5 were computed for 0x32 */
    static const uint8_t steps[3] = {0x72, 0x32, 0x72}; /* pin 6: 1, 0, 1 */
    for (int i = 0; i < 3; i++) {
        r = i2c_write8(t, RS_PCA9539A_ADDR, RS_PCA_OUT0, steps[i]);
        if (r != RS_OK) return r;
        sleep_ms(10);
    }
    r = rs_i2c_read8(t, RS_PCA9539A_ADDR, RS_PCA_OUT0, &out);
    if (r != RS_OK) return r;
    return out == 0x72 ? RS_OK : RS_ERR_STATE;
}

#define RS_ADV7604_HDMI_ADDR 0x68

int rs_rx_read_status(rs_transport *t, rs_rx_status *st)
{
    if (t == NULL || st == NULL) return RS_ERR_ARG;
    struct { uint8_t addr, reg; uint8_t *dst; } plan[] = {
        {RS_ADV7604_IO_ADDR, 0x0C, &st->io_0c},   {RS_ADV7604_IO_ADDR, 0x60, &st->io_60},
        {RS_ADV7604_IO_ADDR, 0x6A, &st->io_6a},   {RS_ADV7604_IO_ADDR, 0x6F, &st->io_6f},
        {RS_ADV7604_HDMI_ADDR, 0x05, &st->hdmi_05}, {RS_ADV7604_HDMI_ADDR, 0x07, &st->hdmi_07},
        {RS_ADV7604_HDMI_ADDR, 0x08, &st->hdmi_08}, {RS_ADV7604_HDMI_ADDR, 0x09, &st->hdmi_09},
        {RS_ADV7604_HDMI_ADDR, 0x0A, &st->hdmi_0a},
    };
    for (size_t i = 0; i < sizeof plan / sizeof plan[0]; i++) {
        int r = rs_i2c_read8(t, plan[i].addr, plan[i].reg, plan[i].dst);
        if (r != RS_OK) return r;
    }
    for (uint8_t k = 0; k < 12; k++) {
        int r = rs_i2c_read8(t, RS_ADV7604_IO_ADDR, (uint8_t)(0xF3 + k), &st->io_map_addr[k]);
        if (r != RS_OK) return r;
    }
    return RS_OK;
}

int rs_rx_pll_gear(rs_transport *t, int locked)
{
    if (t == NULL) return RS_ERR_ARG;
    int r = i2c_write8(t, 0x68, 0x9D, 0x01);
    if (r == RS_OK && locked) r = i2c_write8(t, 0x68, 0x9D, 0x00);
    return r;
}

int rs_rx_cp_adjust(rs_transport *t, int brightness, int contrast, int saturation)
{
    if (!t || brightness < -128 || brightness > 127 || contrast < 0 || contrast > 255 || saturation < 0 || saturation > 255)
        return RS_ERR_ARG;
    int on = brightness != 0 || contrast != 128 || saturation != 128;
    int r = i2c_write8(t, 0x44, 0x3A, (uint8_t)contrast);
    if (r == RS_OK) r = i2c_write8(t, 0x44, 0x3B, (uint8_t)saturation);
    if (r == RS_OK) r = i2c_write8(t, 0x44, 0x3C, (uint8_t)(int8_t)brightness);
    if (r == RS_OK) r = i2c_write8(t, 0x44, 0x3E, on ? 0x80 : 0x00);
    return r;
}

uint8_t rs_volume_code(int percent)
{
    if (percent <= 0) return 0x3F;
    if (percent >= 100) return 0x00;
    double att = -20.0 * log10(percent / 100.0);
    int a = (int)(att + 0.5);
    return (uint8_t)(a > 62 ? 62 : a);
}

static int mixer_pairs(rs_transport *t, uint8_t cap_reg, uint8_t pt_reg, int capture_pct, int passthrough_pct)
{
    if (!t) return RS_ERR_ARG;
    uint8_t c = rs_volume_code(capture_pct), p = rs_volume_code(passthrough_pct);
    int r = i2c_write8(t, 0x94, cap_reg, c);
    if (r == RS_OK) r = i2c_write8(t, 0x94, (uint8_t)(cap_reg + 1), c);
    if (r == RS_OK) r = i2c_write8(t, 0x94, pt_reg, p);
    if (r == RS_OK) r = i2c_write8(t, 0x94, (uint8_t)(pt_reg + 1), p);
    return r;
}

int rs_mixer_set_volume(rs_transport *t, int capture_pct, int passthrough_pct)
{
    return mixer_pairs(t, 0x47, 0x4F, capture_pct, passthrough_pct); /* V2 */
}

int rs_mixer_set_aux_volume(rs_transport *t, int capture_pct, int passthrough_pct)
{
    return mixer_pairs(t, 0x45, 0x4D, capture_pct, passthrough_pct); /* V1 */
}
