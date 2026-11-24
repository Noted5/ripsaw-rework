/* Status screens drawn natively (CoreGraphics + CoreText): soft glow, a large icon tile, the system font,
 * smoothed (squircle) corners and rounded shapes that drift at the edges. Design: decision 019 and the
 * "Ripsaw status screens" mockup. No OBS calls here, so a small tool can render test images.
 *
 * Use: rs_scr_set() when the screen or its detail changes (draws the still parts once), then
 * rs_scr_frame() for every output frame (copies the still parts and draws the moving shapes on top). */
#ifndef RS_SCREEN_RENDER_H
#define RS_SCREEN_RENDER_H

#include <stddef.h>
#include <stdint.h>

#include "screens.h" /* rs_screen */

typedef struct rs_scr rs_scr;

/* width x height BGRA (premultiplied, opaque). Returns NULL on failure. */
rs_scr *rs_scr_create(unsigned width, unsigned height);
void rs_scr_destroy(rs_scr *r);

/* Selects the screen. `detail` (may be NULL) is the session's input detail, e.g. "Input: 3840x2160p 60 Hz";
 * it is shown in a chip on the unsupported-mode screen. Redraws the still layer only when something changed. */
void rs_scr_set(rs_scr *r, rs_screen kind, const char *detail);

/* Draws the frame for animation time `t` (seconds, any origin) and returns the BGRA pixels; *stride gets the
 * bytes per row. The pointer stays valid until the next call. */
const uint8_t *rs_scr_frame(rs_scr *r, double t, size_t *stride);

/* Number of drifting shapes (for tests). */
unsigned rs_scr_shape_count(void);

#endif
