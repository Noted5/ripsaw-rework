/* High-level Ripsaw operations built on a transport. */
#ifndef RS_RIPSAW_H
#define RS_RIPSAW_H
#include <stdint.h>
#include "transport.h"

#define RS_FPGA_I2C_ADDR 0x20
#define RS_ADV7604_IO_ADDR 0x40

/* One-byte register read on I2C bus 0 (opcode 0x02). The real transport
 * refuses the packet unless it is on the allowlist. */
int rs_i2c_read8(rs_transport *t, uint8_t addr8, uint8_t reg, uint8_t *value);

/* Reads FPGA register 0x00 (version) with allowlist entry P1. */
int rs_fpga_read_version(rs_transport *t, uint8_t *version);

/* Reads ADV7604 IO-map register 0xFB (reset default 0x68 on an ADV7604)
 * with allowlist entry P2. */
int rs_adv7604_read_id(rs_transport *t, uint8_t *value);

/* Releases the ADV7604 reset the way the Windows driver's constructor does:
 * PCA9539A output port 0 pin 1 := 1, then pin 0 := 0 (allowlist W1, W2).
 * Guarded: refuses (RS_ERR_STATE, nothing written) unless config port 0 is
 * 0x00 and output port 0 is 0x31; reads back 0x32 afterwards. */
int rs_release_receiver_reset(rs_transport *t);

/* ADV7604 reset pulse as in the driver's TVAPP_MainReset: PCA9539A port 0
 * pin 6 := 1, 10 ms, := 0, 10 ms, := 1, 10 ms (allowlist W3, W4, W5).
 * Guarded: refuses unless config port 0 is 0x00 and output port 0 is 0x32;
 * reads back 0x72 afterwards. */
int rs_pulse_receiver_reset(rs_transport *t);

#endif
