/* HDCP detection and protected-content frame (see protect.h). */
#include "protect.h"

#include <string.h>

#include "ripsaw.h"

int rs_rx_read_hdcp(rs_transport *t, int *encrypted)
{
    if (!t || !encrypted) return RS_ERR_ARG;
    uint8_t io6f = 0, h05 = 0;
    int r = rs_i2c_read8(t, 0x40, 0x6F, &io6f);
    if (r == RS_OK) r = rs_i2c_read8(t, 0x68, 0x05, &h05);
    if (r != RS_OK) return r;
    *encrypted = (io6f & 0x01) || (h05 & 0x40);
    return RS_OK;
}

/* 5x7 glyphs, one byte per row, low 5 bits, MSB = left. Only the letters needed. */
static const struct { char c; uint8_t rows[7]; } FONT[] = {
    {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}}, {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
    {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}}, {'T', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
    {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}}, {'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}},
    {'D', {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}}, {'N', {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}},
    {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}}, {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
    {' ', {0, 0, 0, 0, 0, 0, 0}},
};

static const uint8_t *glyph(char c)
{
    for (size_t i = 0; i < sizeof FONT / sizeof FONT[0]; i++)
        if (FONT[i].c == c) return FONT[i].rows;
    return FONT[sizeof FONT / sizeof FONT[0] - 1].rows;
}

static void put_y(uint8_t *f, unsigned w, unsigned x, unsigned y, uint8_t v) { f[((size_t)y * w + x) * 2 + 1] = v; }

void rs_make_protected_frame(uint8_t *uyvy, unsigned width, unsigned height)
{
    if (!uyvy || width < 2 || height < 1) return;
    size_t px = (size_t)width * height;
    for (size_t i = 0; i < px; i++) { uyvy[2 * i] = 128; uyvy[2 * i + 1] = 24; } /* near-black, neutral */
    static const char *lines[2] = {"PROTECTED CONTENT", "HDCP"};
    for (int ln = 0; ln < 2; ln++) {
        const char *s = lines[ln];
        size_t n = strlen(s);
        unsigned scale = width / (unsigned)(n * 6 + 6);
        if (scale > height / 24) scale = height / 24;
        if (scale < 1) scale = 1;
        unsigned tw = (unsigned)n * 6 * scale, x0 = (width - tw) / 2;
        unsigned y0 = ln == 0 ? height / 2 - 9 * scale : height / 2 + 2 * scale;
        for (size_t k = 0; k < n; k++) {
            const uint8_t *g = glyph(s[k]);
            for (unsigned r = 0; r < 7; r++)
                for (unsigned c = 0; c < 5; c++) {
                    if (!(g[r] & (0x10 >> c))) continue;
                    for (unsigned dy = 0; dy < scale; dy++)
                        for (unsigned dx = 0; dx < scale; dx++) {
                            unsigned x = x0 + (unsigned)k * 6 * scale + c * scale + dx, y = y0 + r * scale + dy;
                            if (x < width && y < height) put_y(uyvy, width, x, y, 220);
                        }
                }
        }
    }
}
