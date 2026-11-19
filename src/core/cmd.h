/* Encoders for Ripsaw bulk command packets (docs/protocol-spec.md §4.4). */
#ifndef RS_CMD_H
#define RS_CMD_H
#include <stddef.h>
#include <stdint.h>

#define RS_EP_CMD_OUT 0x01
#define RS_EP_CMD_IN 0x81
#define RS_EP_STREAM_IN 0x83

/* I2C write-then-read (opcode 0x02 on bus 0, 0x04 on bus 1).
 * addr8: 8-bit I2C address (even). Returns packet length, or -1 if the
 * arguments are invalid or forbidden (address 0xA0, odd address, sizes). */
int rs_encode_i2c_read(uint8_t addr8, const uint8_t *wdata, uint8_t wlen, uint8_t rlen,
                       unsigned bus, uint8_t *out, size_t cap);

/* I2C write of one register (opcode 0x01 on bus 0, 0x03 on bus 1):
 * packet = op, addr8>>1, 1 (sub-address length), reg, data[n].
 * Returns packet length or -1 (address 0xA0, odd address, sizes, NULL data). */
int rs_encode_i2c_write(uint8_t addr8, uint8_t reg, const uint8_t *data, uint8_t n,
                        unsigned bus, uint8_t *out, size_t cap);

#endif
