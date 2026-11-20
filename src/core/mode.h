/* Input video mode: detection from the ADV7604 (read-only, R2) and mapping to the FPGA's
 * format codes (driver CLFE3::SetVideoInputFormat; docs/batches/F2-video-modes.md). */
#ifndef RS_MODE_H
#define RS_MODE_H
#include <stdint.h>

#include "transport.h"

typedef struct {
    unsigned width, height;    /* active pixels / lines */
    unsigned htotal, vtotal;   /* total pixels per line, total lines per frame */
    unsigned tmds_mhz;         /* TMDS clock, MHz (integer) */
    int interlaced;
    unsigned fps;              /* rounded to 24/25/30/50/60, 0 if unknown */
} rs_mode;

/* Rounds TMDS / (htotal * vtotal) to the nearest standard rate (24, 25, 30, 50, 60) if within
 * 3 %, else 0. Pure. */
unsigned rs_mode_fps(unsigned tmds_mhz, unsigned htotal, unsigned vtotal);

/* FPGA codes for a progressive mode the Ripsaw EDID offers. Returns 0 and sets res and fr, or
 * -1 for an unsupported mode (interlaced, unknown size or rate). Pure. */
int rs_mode_fpga_codes(const rs_mode *m, uint8_t *res, uint8_t *fr);

/* Reads HDMI 0x06 (twice, must agree within 1 MHz), 0x07-0x0B, 0x1E-0x1F, 0x26-0x27. */
int rs_rx_read_mode(rs_transport *t, rs_mode *m);

#endif
