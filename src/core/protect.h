/* HDCP: detect encrypted input and produce a "protected content" frame instead of the
 * card's (receiver-decrypted) pictures. Project rule: protected content is never delivered.
 * Detection, OBSERVED in the driver and Linux:
 *   IO 0x6F bit 0  (driver ADIAPI_RxHdmiGetStatus "Encrypted", port A)
 *   HDMI 0x05 bit 6 (Linux adv7604 "HDCP encrypted content")
 * Either bit set = protected. */
#ifndef RS_PROTECT_H
#define RS_PROTECT_H
#include <stddef.h>
#include <stdint.h>

#include "transport.h"

/* *encrypted = 1 if either indicator is set. Reads only (R1, R2). */
int rs_rx_read_hdcp(rs_transport *t, int *encrypted);

/* Fills a packed UYVY frame (width*2 bytes per line) with a dark background and the text
 * "PROTECTED CONTENT - HDCP" in large letters (own 5x7 font). Pure. */
void rs_make_protected_frame(uint8_t *uyvy, unsigned width, unsigned height);

#endif
