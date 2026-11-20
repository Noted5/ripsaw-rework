/* Generated status screens (own design, drawn in code): shown instead of the card's picture
 * when there is no usable input. They give the same information as the Windows driver's
 * status bitmaps, without using them. */
#ifndef RS_SCREENS_H
#define RS_SCREENS_H
#include <stddef.h>
#include <stdint.h>

typedef enum {
    RS_SCREEN_NO_SIGNAL = 0, /* receiver not locked: cable, or source off */
    RS_SCREEN_OUT_OF_RANGE,  /* locked, but a mode the card cannot capture */
    RS_SCREEN_CONNECTING,    /* card found, starting */
    RS_SCREEN_PROTECTED,     /* HDCP-encrypted input (never captured) */
    RS_SCREEN_NO_DEVICE,     /* card not found on USB */
    RS_SCREEN_COUNT
} rs_screen;

/* Fills a packed UYVY frame (BT.709 full range, width*2 bytes per line, width even) with the
 * screen for `kind`. `detail` (may be NULL) is an extra line, e.g. the detected input mode.
 * Pure; no allocation. */
void rs_make_screen(uint8_t *uyvy, unsigned width, unsigned height, rs_screen kind, const char *detail);

/* Title text of a screen, e.g. "NO SIGNAL". */
const char *rs_screen_title(rs_screen kind);

#endif
