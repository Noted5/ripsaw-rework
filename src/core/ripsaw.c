/* High-level operations. */
#include "ripsaw.h"

#include "cmd.h"

#define RS_REPLY_CAP 1024 /* one full packet: a long reply is data, not an overflow */
#define RS_CMD_TIMEOUT_MS 1000

int rs_fpga_read_version(rs_transport *t, uint8_t *version)
{
    if (t == NULL || version == NULL) return RS_ERR_ARG;
    uint8_t reg = 0x00, pkt[8], reply[RS_REPLY_CAP];
    int n = rs_encode_i2c_read(RS_FPGA_I2C_ADDR, &reg, 1, 1, 0, pkt, sizeof pkt);
    if (n < 0) return RS_ERR_ARG;
    size_t got = 0;
    int r = t->bulk_out(t, RS_EP_CMD_OUT, pkt, (size_t)n, &got, RS_CMD_TIMEOUT_MS);
    if (r != RS_OK) return r;
    if (got != (size_t)n) return RS_ERR_IO;
    r = t->bulk_in(t, RS_EP_CMD_IN, reply, sizeof reply, &got, RS_CMD_TIMEOUT_MS);
    if (r != RS_OK) return r;
    if (got < 1) return RS_ERR_IO;
    *version = reply[0];
    return RS_OK;
}
