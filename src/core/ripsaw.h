/* High-level Ripsaw operations built on a transport. */
#ifndef RS_RIPSAW_H
#define RS_RIPSAW_H
#include <stdint.h>
#include "transport.h"

#define RS_FPGA_I2C_ADDR 0x20

/* Reads FPGA register 0x00 (version) with allowlist entry P1. */
int rs_fpga_read_version(rs_transport *t, uint8_t *version);

#endif
