/* Latency clock decoder (see latency.h). */
#include "latency.h"

static int cell_white(const uint8_t *f, unsigned w, unsigned h, unsigned cell, double yfrac)
{
    unsigned x = (unsigned)(((double)cell + 0.5) * (double)w / 40.0);
    unsigned y = (unsigned)(yfrac * (double)h);
    unsigned sum = 0, n = 0;
    for (int dy = -2; dy <= 2; dy++)
        for (int dx = -4; dx <= 4; dx += 2) {
            unsigned xx = x + (unsigned)dx, yy = y + (unsigned)dy;
            if (xx >= w || yy >= h) continue;
            sum += f[(size_t)yy * w * 2 + (size_t)xx * 2 + 1]; /* Y of UYVY */
            n++;
        }
    return n && sum / n >= 128;
}

static int decode_row(const uint8_t *f, unsigned w, unsigned h, double yfrac, uint32_t *out)
{
    if (!cell_white(f, w, h, 0, yfrac) || cell_white(f, w, h, 1, yfrac)) return 0;
    for (unsigned i = 34; i < 40; i++)
        if (cell_white(f, w, h, i, yfrac)) return 0;
    uint32_t v = 0;
    for (unsigned i = 2; i <= 33; i++) v = (v << 1) | (uint32_t)cell_white(f, w, h, i, yfrac);
    *out = v;
    return 1;
}

int rs_latency_decode(const uint8_t *frame, unsigned width, unsigned height, uint32_t *code)
{
    if (!frame || width < 80 || height < 20 || !code) return 0;
    uint32_t a = 0, b = 0;
    if (!decode_row(frame, width, height, 0.45, &a) || !decode_row(frame, width, height, 0.60, &b)) return 0;
    if (a != b) return 0;
    *code = a;
    return 1;
}
