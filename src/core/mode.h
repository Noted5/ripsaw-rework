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
    int ntsc;                  /* 1: the 1000/1001 rate (59.94), 0: exact (60) or not determined */
} rs_mode;

/* Rounds TMDS / (htotal * vtotal) to the nearest standard rate (24, 25, 30, 50, 60) if within
 * 3 %, else 0. Pure. */
unsigned rs_mode_fps(unsigned tmds_mhz, unsigned htotal, unsigned vtotal);

/* 60 vs 59.94 Hz from the receiver's CP measurement (CP 0xB1[5:0]:0xB2, 14 bits), with the reference
 * values the AVerMedia GC551 driver uses (CheckTheFrameRate): 1080p 3385/3387, 720p 5082/5087,
 * 480p 7264/7263. Returns 1 for 59.94, 0 for 60, -1 if the mode is not one of these. Pure. */
int rs_mode_is_ntsc(unsigned width, unsigned height, unsigned fps, unsigned cp_lines);
/* Reads CP 0xB1 and 0xB2 (R5 reads) into the 14-bit measurement. */
int rs_rx_read_cp_lines(rs_transport *t, unsigned *value);

/* FPGA codes for a progressive mode the Ripsaw EDID offers. Returns 0 and sets res and fr, or
 * -1 for an unsupported mode (interlaced, unknown size or rate). Pure. */
int rs_mode_fpga_codes(const rs_mode *m, uint8_t *res, uint8_t *fr);

/* OBS's output rate (num/den) against the source rate (fps, ntsc = the 1000/1001 rate). Returns 0 when
 * every source frame lands evenly (same rate, or a whole multiple either way: 60 -> 30, 30 -> 60) and
 * sets *repeat_s = 0; otherwise 1 and *repeat_s = seconds between two repeated (or skipped) frames.
 * Returns -1 for an unknown rate. Pure. */
int rs_rate_mismatch(unsigned fps, int ntsc, unsigned num, unsigned den, double *repeat_s);

/* Reads HDMI 0x06 (twice, must agree within 1 MHz), 0x07-0x0B, 0x1E-0x1F, 0x26-0x27. */
int rs_rx_read_mode(rs_transport *t, rs_mode *m);

#endif
