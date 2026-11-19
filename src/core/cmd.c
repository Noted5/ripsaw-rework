/* Command packet encoders. Layouts: docs/protocol-spec.md §4.4. */
#include "cmd.h"

#include <string.h>

#define RS_I2C_FORBIDDEN_ADDR 0xA0 /* 2-byte-addressed EEPROM (likely FX3 boot) */
#define RS_I2C_MAX_PAYLOAD 60      /* driver limit for sub-address + data */

int rs_encode_i2c_read(uint8_t addr8, const uint8_t *wdata, uint8_t wlen, uint8_t rlen,
                       unsigned bus, uint8_t *out, size_t cap)
{
    if (out == NULL || (wlen > 0 && wdata == NULL)) return -1;
    if ((addr8 & 1u) != 0 || addr8 == RS_I2C_FORBIDDEN_ADDR) return -1;
    if (bus > 1 || rlen == 0 || wlen > RS_I2C_MAX_PAYLOAD || rlen > RS_I2C_MAX_PAYLOAD) return -1;
    size_t n = 4u + wlen;
    if (cap < n) return -1;
    out[0] = bus == 0 ? 0x02 : 0x04;
    out[1] = (uint8_t)(addr8 >> 1);
    out[2] = wlen;
    out[3] = rlen;
    if (wlen) memcpy(out + 4, wdata, wlen);
    return (int)n;
}

int rs_encode_i2c_write(uint8_t addr8, uint8_t reg, const uint8_t *data, uint8_t n,
                        unsigned bus, uint8_t *out, size_t cap)
{
    if (out == NULL || data == NULL || n == 0) return -1;
    if ((addr8 & 1u) != 0 || addr8 == RS_I2C_FORBIDDEN_ADDR) return -1;
    if (bus > 1 || 1u + n > RS_I2C_MAX_PAYLOAD) return -1;
    size_t len = 4u + n;
    if (cap < len) return -1;
    out[0] = bus == 0 ? 0x01 : 0x03;
    out[1] = (uint8_t)(addr8 >> 1);
    out[2] = 1; /* sub-address length */
    out[3] = reg;
    memcpy(out + 4, data, n);
    return (int)len;
}
