/* High-level operations. */
#include "ripsaw.h"

#include "cmd.h"

#define RS_REPLY_CAP 1024 /* one full packet: a long reply is data, not an overflow */
#define RS_CMD_TIMEOUT_MS 1000

/* One-byte I2C register read on bus 0. The packet must be on the allowlist,
 * or the real transport refuses it. */
int rs_i2c_read8(rs_transport *t, uint8_t addr8, uint8_t reg, uint8_t *value)
{
    if (t == NULL || value == NULL) return RS_ERR_ARG;
    uint8_t pkt[8], reply[RS_REPLY_CAP];
    int n = rs_encode_i2c_read(addr8, &reg, 1, 1, 0, pkt, sizeof pkt);
    if (n < 0) return RS_ERR_ARG;
    size_t got = 0;
    int r = t->bulk_out(t, RS_EP_CMD_OUT, pkt, (size_t)n, &got, RS_CMD_TIMEOUT_MS);
    if (r != RS_OK) return r;
    if (got != (size_t)n) return RS_ERR_IO;
    r = t->bulk_in(t, RS_EP_CMD_IN, reply, sizeof reply, &got, RS_CMD_TIMEOUT_MS);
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
