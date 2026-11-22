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
/* One-byte I2C write on bus 0 (01 addr7 01 reg value); the transport enforces the allowlist. */
int rs_i2c_write8(rs_transport *t, uint8_t addr8, uint8_t reg, uint8_t value);
/* As rs_i2c_read8 on I2C bus 0 or 1 (opcode 0x02 or 0x04). */
int rs_i2c_read8_bus(rs_transport *t, uint8_t addr8, uint8_t reg, unsigned bus, uint8_t *value);

/* Reads FPGA register 0x00 (version) with allowlist entry P1. */
int rs_fpga_read_version(rs_transport *t, uint8_t *version);
/* Batch S1: ADV7604 CP picture adjustment. brightness -128..127 (0 neutral), contrast and saturation
 * 0..255 (128 neutral). All neutral: neutral values are written and the adjustment is switched off. */
int rs_rx_cp_adjust(rs_transport *t, int brightness, int contrast, int saturation);
/* Batch V1: volume in percent (0..100) -> CS42L73 attenuation code (0x00 = 0 dB, 1 dB steps, 0x3F = mute). */
uint8_t rs_volume_code(int percent);
/* Batch V2: console (HDMI "game" input) volume to capture (USB, 0x47/48) and pass-through (HDMI OUT, 0x4F/50), 0..100 %. */
int rs_mixer_set_volume(rs_transport *t, int capture_pct, int passthrough_pct);
/* Batch V1: analog 3.5 mm ("external") input volume to capture (0x45/46) and pass-through (0x4D/4E), 0..100 %. */
int rs_mixer_set_aux_volume(rs_transport *t, int capture_pct, int passthrough_pct);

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

typedef struct {
    uint8_t io_0c, io_60, io_6a, io_6f;
    uint8_t io_map_addr[12]; /* IO 0xF3..0xFE */
    uint8_t hdmi_05, hdmi_07, hdmi_08, hdmi_09, hdmi_0a;
} rs_rx_status;

/* Reads the ADV7604 status registers used by the Linux adv7604 driver
 * (power, TMDS detect/lock, cable detect, HDMI mode, active size), using the
 * read patterns R1/R2 only. */
int rs_rx_read_status(rs_transport *t, rs_rx_status *st);

/* TMDS PLL gear selection (ADI Recommendations 1.2.9; driver 0x41a64 / 0x3e73c): locked = 1 writes
 * HDMI 0x9D := 0x01 then := 0x00 (re-select the gear for the current clock); locked = 0 writes 0x01. */
int rs_rx_pll_gear(rs_transport *t, int locked);

#endif
