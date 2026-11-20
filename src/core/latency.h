/* Decoder for the latency clock page (tools/latency/clock.html): two identical rows of 40
 * cells encode the sender's wall-clock time in ms (low 32 bits). Pure function, no I/O. */
#ifndef RS_LATENCY_H
#define RS_LATENCY_H
#include <stddef.h>
#include <stdint.h>

/* frame: packed UYVY, width*2 bytes per line. Returns 1 and sets *code if both rows decode
 * to the same valid value (markers present), else 0 (no clock on screen, or a torn frame). */
int rs_latency_decode(const uint8_t *frame, unsigned width, unsigned height, uint32_t *code);

#endif
