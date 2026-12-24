/* Windows text for the status screens: Segoe UI glyph outlines from GDI, filled by cg-soft.c.
 * The outlines are read unhinted at 2048 units per em (the font's own grid), so any size is exact. */
#include "cg-soft.h"

#include <stdlib.h>
#include <windows.h>

#define EM 2048

static double fx(FIXED f) { return f.value + f.fract / 65536.0; }

static void glyph_path(CGContextRef c, const uint8_t *buf, DWORD size, double x, double y, double k)
{
    const uint8_t *p = buf, *end = buf + size;
    while (p + sizeof(TTPOLYGONHEADER) <= end) {
        const TTPOLYGONHEADER *h = (const TTPOLYGONHEADER *)(const void *)p;
        const uint8_t *q = p + sizeof *h, *qe = p + h->cb;
        double cx = fx(h->pfxStart.x), cy = fx(h->pfxStart.y); /* font units, y up */
#define PX(v) (x + (v) * k)
#define PY(v) (y - (v) * k)
        CGContextMoveToPoint(c, PX(cx), PY(cy));
        while (q < qe) {
            const TTPOLYCURVE *cv = (const TTPOLYCURVE *)(const void *)q;
            unsigned n = cv->cpfx;
            if (cv->wType == TT_PRIM_LINE) {
                for (unsigned i = 0; i < n; i++) {
                    cx = fx(cv->apfx[i].x);
                    cy = fx(cv->apfx[i].y);
                    CGContextAddLineToPoint(c, PX(cx), PY(cy));
                }
            } else if (cv->wType == TT_PRIM_QSPLINE) {
                for (unsigned i = 0; i + 1 < n; i++) { /* control points; on-curve points between them are implied */
                    double bx = fx(cv->apfx[i].x), by = fx(cv->apfx[i].y);
                    double ex = fx(cv->apfx[i + 1].x), ey = fx(cv->apfx[i + 1].y);
                    if (i + 2 < n) { ex = (bx + ex) / 2; ey = (by + ey) / 2; }
                    CGContextAddCurveToPoint(c, PX(cx + (bx - cx) * 2 / 3), PY(cy + (by - cy) * 2 / 3),
                                             PX(ex + (bx - ex) * 2 / 3), PY(ey + (by - ey) * 2 / 3), PX(ex), PY(ey));
                    cx = ex;
                    cy = ey;
                }
            }
            q += sizeof *cv + (n ? n - 1 : 0) * sizeof(POINTFX);
        }
        CGContextClosePath(c);
#undef PX
#undef PY
        p = qe;
    }
}

double rs_soft_text(CGContextRef c, const char *utf8, double x, double y, double size, int bold, double kern_em)
{
    wchar_t w[256];
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, 256);
    if (n <= 1) return 0;
    HDC dc = CreateCompatibleDC(NULL);
    if (!dc) return 0;
    HFONT font = CreateFontW(-EM, 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS,
                             CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HGDIOBJ old = SelectObject(dc, font);
    static const MAT2 id = {{0, 1}, {0, 0}, {0, 0}, {0, 1}};
    double k = size / EM, pen = 0;
    for (int i = 0; i < n - 1; i++) {
        GLYPHMETRICS gm;
        DWORD sz = GetGlyphOutlineW(dc, w[i], GGO_NATIVE | GGO_UNHINTED, &gm, 0, NULL, &id);
        if (sz == GDI_ERROR) continue;
        if (c && sz) {
            uint8_t *buf = malloc(sz);
            if (buf && GetGlyphOutlineW(dc, w[i], GGO_NATIVE | GGO_UNHINTED, &gm, sz, buf, &id) != GDI_ERROR)
                glyph_path(c, buf, sz, x + pen, y, k);
            free(buf);
        }
        pen += gm.gmCellIncX * k + kern_em * size;
    }
    SelectObject(dc, old);
    DeleteObject(font);
    DeleteDC(dc);
    return pen;
}
