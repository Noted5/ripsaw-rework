/* Status screens drawn with CoreGraphics and CoreText (see screen-render.h, decision 019). On Windows
 * the same calls go to a small software renderer (cg-soft.h, decision 024).
 * All geometry is written for a 1920 x 1080 canvas with y pointing down, like the mockup's SVG;
 * other sizes are scaled. */
#include "screen-render.h"

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#else
#include "cg-soft.h"
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CW 1920.0
#define CH 1080.0
#define NSHAPES 32

/* ---------------------------------------------------------------- screens and copy */

typedef struct {
    const char *title;
    const char *body[2];
    unsigned tone;  /* 0xRRGGBB */
    int icon;       /* ICON_* */
} screen_copy;

enum { ICON_CABLE, ICON_MONITOR, ICON_SPINNER, ICON_LOCK, ICON_USB };

static const screen_copy COPY[RS_SCREEN_COUNT] = {
    [RS_SCREEN_NO_SIGNAL] = {"No signal", {"Check that the HDMI cable is connected", "and your console or PC is turned on."},
                             0xF5B547, ICON_CABLE},
    [RS_SCREEN_OUT_OF_RANGE] = {"Unsupported video mode",
                                {"The card captures up to 1080p at 60 Hz.", "Set the source to 1080p or 720p."}, 0xF5B547,
                                ICON_MONITOR},
    [RS_SCREEN_CONNECTING] = {"Starting the capture card", {"This takes a few seconds.", NULL}, 0x6EA8FF, ICON_SPINNER},
    [RS_SCREEN_PROTECTED] = {"Protected content",
                             {"The source is sending HDCP-protected video,", "which can't be captured. Turn off HDCP in its settings."},
                             0xFF7A8E, ICON_LOCK},
    [RS_SCREEN_NO_DEVICE] = {"Capture card not found", {"Connect the Ripsaw to a USB 3 port.", "It's picked up automatically."},
                             0xA3AEC2, ICON_USB},
};

/* ---------------------------------------------------------------- drifting shapes (same list as the mockup) */

enum { SH_SQUIRCLE, SH_CIRCLE, SH_PLUS, SH_RING, SH_PILL };

typedef struct {
    double x, y, size, rot, dur, delay, ax, ay, turn;
    int kind, tinted;
} shape;

static shape g_shapes[NSHAPES];
static unsigned g_nshapes;
static int g_shapes_ready;

static uint32_t g_seed;
static double rnd(void)
{
    g_seed = g_seed * 1664525u + 1013904223u;
    return g_seed / 4294967296.0;
}
static double jsround(double v) { return floor(v + 0.5); }
static double round1(double v) { return floor(v * 10.0 + 0.5) / 10.0; }

static void shape_motion(shape *o)
{
    o->kind = (int)floor(rnd() * 5);
    o->rot = jsround(rnd() * 90 - 45);
    o->tinted = rnd() < .45;
    o->dur = round1(5 + rnd() * 4);
    o->delay = round1(-rnd() * 9);
    o->ax = jsround(rnd() * 28 - 14);
    o->ay = jsround(-12 - rnd() * 14);
    o->turn = jsround(rnd() * 32 - 16);
}

/* Fixed layout: one shape seeded near each corner and edge, then random places outside the middle,
 * never too close to each other. Deterministic (seed 7), identical to the mockup's generator. */
static void make_shapes(void)
{
    if (g_shapes_ready) return;
    g_seed = 7;
    static const double seeds[8][2] = {{110, 100}, {1810, 100}, {110, 980}, {1810, 980},
                                       {330, 70},  {1590, 1010}, {70, 560}, {1850, 520}};
    unsigned n = 0;
    for (unsigned i = 0; i < 8; i++) {
        shape *o = &g_shapes[n++];
        o->x = seeds[i][0];
        o->y = seeds[i][1];
        o->size = jsround(32 + rnd() * 36);
        shape_motion(o);
    }
    unsigned tries = 0;
    while (n < NSHAPES && tries++ < 4000) {
        double x = 40 + rnd() * 1840, y = 40 + rnd() * 1000, size = 24 + rnd() * 46;
        if (x > 540 && x < 1380 && y > 170 && y < 910) continue; /* keep the middle clear */
        int close = 0;
        for (unsigned k = 0; k < n && !close; k++)
            if (hypot(g_shapes[k].x - x, g_shapes[k].y - y) < (g_shapes[k].size + size) * 1.25) close = 1;
        if (close) continue;
        shape *o = &g_shapes[n++];
        o->x = jsround(x);
        o->y = jsround(y);
        o->size = jsround(size);
        shape_motion(o);
    }
    g_nshapes = n;
    g_shapes_ready = 1;
}

unsigned rs_scr_shape_count(void)
{
    make_shapes();
    return g_nshapes;
}

/* CSS ease-in-out: cubic-bezier(.42, 0, .58, 1) */
static double ease_in_out(double u)
{
    if (u <= 0) return 0;
    if (u >= 1) return 1;
    double s = u;
    for (int i = 0; i < 8; i++) {
        double x = 3 * (1 - s) * (1 - s) * s * .42 + 3 * (1 - s) * s * s * .58 + s * s * s - u;
        double dx = 3 * (1 - s) * (1 - s) * .42 + 6 * (1 - s) * s * (.58 - .42) + 3 * s * s * (1 - .58);
        if (fabs(dx) < 1e-6) break;
        s -= x / dx;
        if (s < 0) s = 0;
        if (s > 1) s = 1;
    }
    return 3 * s * s - 2 * s * s * s;
}

/* 0 -> 1 -> 0 over `dur` seconds, eased both ways (keyframes 0 %, 50 %, 100 %) */
static double drift(const shape *o, double t)
{
    double p = fmod(t - o->delay, o->dur) / o->dur;
    if (p < 0) p += 1;
    return p < .5 ? ease_in_out(p * 2) : 1 - ease_in_out((p - .5) * 2);
}

/* ---------------------------------------------------------------- drawing helpers */

struct rs_scr {
    unsigned w, h;
    size_t stride;
    uint8_t *base, *buf; /* still layer, output frame */
    CGContextRef ctx;    /* draws into buf */
    CGContextRef bctx;   /* draws into base */
    CGColorSpaceRef cs;
    int kind;
    char detail[96];
    int have;
    double tile_y; /* icon tile top, for the spinner */
};

static CGColorRef rgba(unsigned rgb, double a, CGColorSpaceRef cs)
{
    CGFloat c[4] = {((rgb >> 16) & 255) / 255.0, ((rgb >> 8) & 255) / 255.0, (rgb & 255) / 255.0, a};
    return CGColorCreate(cs, c);
}
static void set_stroke(CGContextRef c, unsigned rgb, double a, double width, CGColorSpaceRef cs)
{
    CGColorRef col = rgba(rgb, a, cs);
    CGContextSetStrokeColorWithColor(c, col);
    CGColorRelease(col);
    CGContextSetLineWidth(c, width);
    CGContextSetLineCap(c, kCGLineCapRound);
    CGContextSetLineJoin(c, kCGLineJoinRound);
}
static void set_fill(CGContextRef c, unsigned rgb, double a, CGColorSpaceRef cs)
{
    CGColorRef col = rgba(rgb, a, cs);
    CGContextSetFillColorWithColor(c, col);
    CGColorRelease(col);
}

/* circular arc as one cubic, from p0 to p0 + (dx, dy) around `center` (sweep under 90 degrees) */
static void arc_to(CGMutablePathRef p, double cx, double cy, double r, double dx, double dy)
{
    CGPoint p0 = CGPathGetCurrentPoint(p);
    double x3 = p0.x + dx, y3 = p0.y + dy;
    double a0 = atan2(p0.y - cy, p0.x - cx), a1 = atan2(y3 - cy, x3 - cx);
    double sweep = a1 - a0;
    while (sweep <= -M_PI) sweep += 2 * M_PI;
    while (sweep > M_PI) sweep -= 2 * M_PI;
    double k = 4.0 / 3.0 * tan(sweep / 4) * r;
    CGPathAddCurveToPoint(p, NULL, p0.x - k * sin(a0), p0.y + k * cos(a0), x3 + k * sin(a1), y3 - k * cos(a1), x3, y3);
}

/* rounded rectangle with 60 % corner smoothing (squircle), same construction as the mockup */
static void add_squircle(CGMutablePathRef path, double x, double y, double w, double h, double r)
{
    const double s = 0.6;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    double p = (1 + s) * r;
    if (p > w / 2) p = w / 2;
    if (p > h / 2) p = h / 2;
    double rad = M_PI / 180;
    double arcMeasure = 90 * (1 - s);
    double arcLen = sin(arcMeasure / 2 * rad) * r * M_SQRT2;
    double alpha = (90 - arcMeasure) / 2;
    double p3p4 = r * tan(alpha / 2 * rad);
    double beta = 45 * s;
    double c = p3p4 * cos(beta * rad);
    double d = c * tan(beta * rad);
    double b = (p - arcLen - c - d) / 3;
    double a = 2 * b;
#define REL_CURVE(x1, y1, x2, y2, x3, y3)                                                                          \
    do {                                                                                                         \
        CGPoint q = CGPathGetCurrentPoint(path);                                                                 \
        CGPathAddCurveToPoint(path, NULL, q.x + (x1), q.y + (y1), q.x + (x2), q.y + (y2), q.x + (x3), q.y + (y3)); \
    } while (0)
    CGPathMoveToPoint(path, NULL, x + w - p, y);
    REL_CURVE(a, 0, a + b, 0, a + b + c, d);
    arc_to(path, x + w - r, y + r, r, arcLen, arcLen);
    REL_CURVE(d, c, d, b + c, d, a + b + c);
    CGPathAddLineToPoint(path, NULL, x + w, y + h - p);
    REL_CURVE(0, a, 0, a + b, -d, a + b + c);
    arc_to(path, x + w - r, y + h - r, r, -arcLen, arcLen);
    REL_CURVE(-c, d, -(b + c), d, -(a + b + c), d);
    CGPathAddLineToPoint(path, NULL, x + p, y + h);
    REL_CURVE(-a, 0, -(a + b), 0, -(a + b + c), -d);
    arc_to(path, x + r, y + h - r, r, -arcLen, -arcLen);
    REL_CURVE(-d, -c, -d, -(b + c), -d, -(a + b + c));
    CGPathAddLineToPoint(path, NULL, x, y + p);
    REL_CURVE(0, -a, 0, -(a + b), d, -(a + b + c));
    arc_to(path, x + r, y + r, r, arcLen, -arcLen);
    REL_CURVE(c, -d, b + c, -d, a + b + c, -d);
    CGPathCloseSubpath(path);
#undef REL_CURVE
}

static void squircle_path(CGContextRef ctx, double x, double y, double w, double h, double r)
{
    CGMutablePathRef p = CGPathCreateMutable();
    add_squircle(p, x, y, w, h, r);
    CGContextAddPath(ctx, p);
    CGPathRelease(p);
}

static CGGradientRef gradient(CGColorSpaceRef cs, unsigned rgb, const double *alphas, const double *locs, int n)
{
    CGFloat comp[4 * 8], loc[8];
    for (int i = 0; i < n && i < 8; i++) {
        comp[4 * i + 0] = ((rgb >> 16) & 255) / 255.0;
        comp[4 * i + 1] = ((rgb >> 8) & 255) / 255.0;
        comp[4 * i + 2] = (rgb & 255) / 255.0;
        comp[4 * i + 3] = alphas[i];
        loc[i] = locs[i];
    }
    return CGGradientCreateWithColorComponents(cs, comp, loc, (size_t)n);
}

/* elliptical radial gradient centered at (cx, cy) with radii (rx, ry) */
static void radial(CGContextRef ctx, CGColorSpaceRef cs, double cx, double cy, double rx, double ry, unsigned rgb,
                   const double *alphas, const double *locs, int n)
{
    CGGradientRef g = gradient(cs, rgb, alphas, locs, n);
    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx, cx, cy);
    CGContextScaleCTM(ctx, rx, ry);
    CGContextDrawRadialGradient(ctx, g, CGPointZero, 0, CGPointZero, 1, 0);
    CGContextRestoreGState(ctx);
    CGGradientRelease(g);
}

/* ---------------------------------------------------------------- text */

#ifdef __APPLE__
static CTFontRef system_font(double size, double weight)
{
    CTFontRef base = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, size, NULL);
    if (!base || weight == 0) return base;
    CFNumberRef w = CFNumberCreate(NULL, kCFNumberDoubleType, &weight);
    const void *tk[] = {kCTFontWeightTrait};
    const void *tv[] = {w};
    CFDictionaryRef traits = CFDictionaryCreate(NULL, tk, tv, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const void *ak[] = {kCTFontTraitsAttribute};
    const void *av[] = {traits};
    CFDictionaryRef attrs = CFDictionaryCreate(NULL, ak, av, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CTFontDescriptorRef bd = CTFontCopyFontDescriptor(base);
    CTFontDescriptorRef d = CTFontDescriptorCreateCopyWithAttributes(bd, attrs);
    CTFontRef f = CTFontCreateWithFontDescriptor(d, size, NULL);
    CFRelease(d);
    CFRelease(bd);
    CFRelease(attrs);
    CFRelease(traits);
    CFRelease(w);
    if (!f) return base;
    CFRelease(base);
    return f;
}

static CTLineRef make_line(const char *text, double size, double weight, double kern_em, unsigned rgb, CGColorSpaceRef cs)
{
    CFStringRef str = CFStringCreateWithCString(NULL, text, kCFStringEncodingUTF8);
    if (!str) return NULL;
    CTFontRef font = system_font(size, weight);
    CGColorRef col = rgba(rgb, 1, cs);
    double kern = kern_em * size;
    CFNumberRef kn = CFNumberCreate(NULL, kCFNumberDoubleType, &kern);
    const void *k[] = {kCTFontAttributeName, kCTForegroundColorAttributeName, kCTKernAttributeName};
    const void *v[] = {font, col, kn};
    CFDictionaryRef attrs = CFDictionaryCreate(NULL, k, v, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFAttributedStringRef as = CFAttributedStringCreate(NULL, str, attrs);
    CTLineRef line = CTLineCreateWithAttributedString(as);
    CFRelease(as);
    CFRelease(attrs);
    CFRelease(kn);
    CGColorRelease(col);
    CFRelease(font);
    CFRelease(str);
    return line;
}

/* draws `text` with its baseline at y; anchor 0 = left at x, 1 = centered on x. Returns the width. */
static double draw_text(CGContextRef ctx, CGColorSpaceRef cs, const char *text, double x, double y, double size,
                        double weight, double kern_em, unsigned rgb, int center)
{
    CTLineRef line = make_line(text, size, weight, kern_em, rgb, cs);
    if (!line) return 0;
    double width = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    CGContextSaveGState(ctx);
    CGContextSetTextMatrix(ctx, CGAffineTransformMakeScale(1, -1)); /* the canvas is y-down */
    CGContextSetTextPosition(ctx, center ? x - width / 2 : x, y);
    CTLineDraw(line, ctx);
    CGContextRestoreGState(ctx);
    CFRelease(line);
    return width;
}

static double text_width(CGColorSpaceRef cs, const char *text, double size, double weight)
{
    CTLineRef line = make_line(text, size, weight, 0, 0xFFFFFF, cs);
    if (!line) return 0;
    double w = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    CFRelease(line);
    return w;
}

#else /* cg-soft.h: glyph outlines filled like any other path */

static double text_width(CGColorSpaceRef cs, const char *text, double size, double weight)
{
    (void)cs;
    return rs_soft_text(NULL, text, 0, 0, size, weight > 0, 0);
}

static double draw_text(CGContextRef ctx, CGColorSpaceRef cs, const char *text, double x, double y, double size,
                        double weight, double kern_em, unsigned rgb, int center)
{
    double width = rs_soft_text(NULL, text, 0, 0, size, weight > 0, kern_em);
    rs_soft_text(ctx, text, center ? x - width / 2 : x, y, size, weight > 0, kern_em);
    set_fill(ctx, rgb, 1, cs);
    CGContextFillPath(ctx);
    return width;
}
#endif

/* ---------------------------------------------------------------- icons (48 x 48 grid, strokes) */

static void line_seg(CGContextRef c, double x0, double y0, double x1, double y1)
{
    CGContextMoveToPoint(c, x0, y0);
    CGContextAddLineToPoint(c, x1, y1);
}

static void draw_icon(CGContextRef c, CGColorSpaceRef cs, int icon, double cx, double cy, double size, unsigned rgb,
                      double sw)
{
    double k = size / 48.0;
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, cx - size / 2, cy - size / 2);
    CGContextScaleCTM(c, k, k);
    set_stroke(c, rgb, 1, sw / k, cs);
    switch (icon) {
    case ICON_CABLE: /* HDMI plug and cable, crossed out */
        CGContextMoveToPoint(c, 12, 9);
        CGContextAddLineToPoint(c, 36, 9);
        CGContextAddLineToPoint(c, 36, 17);
        CGContextAddLineToPoint(c, 32.5, 22);
        CGContextAddLineToPoint(c, 15.5, 22);
        CGContextAddLineToPoint(c, 12, 17);
        CGContextClosePath(c);
        line_seg(c, 18, 13, 30, 13);
        CGContextMoveToPoint(c, 24, 22);
        CGContextAddLineToPoint(c, 24, 29);
        CGContextAddCurveToPoint(c, 24, 35, 20, 38, 14, 38);
        CGContextAddLineToPoint(c, 12, 38);
        line_seg(c, 8, 6, 42, 42);
        CGContextStrokePath(c);
        break;
    case ICON_MONITOR:
        squircle_path(c, 5, 8, 38, 26, 5);
        line_seg(c, 18, 42, 30, 42);
        line_seg(c, 24, 34, 24, 42);
        line_seg(c, 24, 15, 24, 23);
        line_seg(c, 24, 27.5, 24, 28);
        CGContextStrokePath(c);
        break;
    case ICON_SPINNER: /* the faint ring only; the turning arc is drawn per frame */
        set_stroke(c, rgb, .25, sw / k, cs);
        CGContextAddEllipseInRect(c, CGRectMake(8, 8, 32, 32));
        CGContextStrokePath(c);
        break;
    case ICON_LOCK:
        squircle_path(c, 9, 21, 30, 21, 6);
        CGContextMoveToPoint(c, 16, 21);
        CGContextAddLineToPoint(c, 16, 16);
        CGContextAddArc(c, 24, 16, 8, M_PI, 2 * M_PI, 0);
        CGContextAddLineToPoint(c, 32, 21);
        line_seg(c, 24, 29, 24, 34);
        CGContextStrokePath(c);
        break;
    case ICON_USB:
        line_seg(c, 24, 5, 24, 35);
        CGContextMoveToPoint(c, 19, 10);
        CGContextAddLineToPoint(c, 24, 5);
        CGContextAddLineToPoint(c, 29, 10);
        CGContextMoveToPoint(c, 24, 26);
        CGContextAddLineToPoint(c, 15, 20);
        CGContextAddLineToPoint(c, 15, 15);
        CGContextMoveToPoint(c, 24, 22);
        CGContextAddLineToPoint(c, 33, 16);
        CGContextAddLineToPoint(c, 33, 12);
        CGContextAddEllipseInRect(c, CGRectMake(15 - 2.4, 13 - 2.4, 4.8, 4.8));
        CGContextAddRect(c, CGRectMake(30.5, 9.5, 5, 5));
        CGContextAddEllipseInRect(c, CGRectMake(20, 34.5, 8, 8));
        CGContextStrokePath(c);
        break;
    }
    CGContextRestoreGState(c);
}

/* ---------------------------------------------------------------- layout */

#define TILE 184.0
#define TILE_R 52.0
#define CX 960.0

static double tile_top(int has_detail) { return has_detail ? 250 : 290; }

/* "Input: 3840x2160p 60 Hz" -> "Source: 3840 × 2160p at 60 Hz" */
static void detail_text(const char *in, char *out, size_t cap)
{
    unsigned w = 0, h = 0, hz = 0;
    char scan = 'p';
    if (sscanf(in, "Input: %ux%u%c %u Hz", &w, &h, &scan, &hz) == 4)
        snprintf(out, cap, "Source: %u \xC3\x97 %u%s at %u Hz", w, h, scan == 'i' ? "i" : "", hz);
    else
        snprintf(out, cap, "%s", in);
}

static void draw_still(rs_scr *r)
{
    CGContextRef c = r->bctx;
    CGColorSpaceRef cs = r->cs;
    const screen_copy *sc = &COPY[r->kind];
    unsigned tone = sc->tone;
    int has_detail = r->kind == RS_SCREEN_OUT_OF_RANGE && r->detail[0];
    double ty = tile_top(has_detail), icy = ty + TILE / 2;
    r->tile_y = ty;
#ifndef __APPLE__
    rs_soft_precise_begin(c); /* until the end of this function */
#endif

    /* background: vertical gradient */
    {
        CGFloat comp[8] = {0x15 / 255.0, 0x17 / 255.0, 0x1C / 255.0, 1, 0x0B / 255.0, 0x0C / 255.0, 0x10 / 255.0, 1};
        CGFloat loc[2] = {0, 1};
        CGGradientRef g = CGGradientCreateWithColorComponents(cs, comp, loc, 2);
        CGContextDrawLinearGradient(c, g, CGPointMake(0, 0), CGPointMake(0, CH), 0);
        CGGradientRelease(g);
    }
    /* soft glow in the status colour */
    {
        static const double a[] = {.075, .045, .015, 0}, l[] = {0, .3, .65, 1};
        radial(c, cs, CX, CH * .42, CW * .78, CH * .78, tone, a, l, 4);
    }
    /* halo around the tile */
    {
        static const double a[] = {.065, .028, 0}, l[] = {0, .5, 1};
        radial(c, cs, CX, icy, 440, 360, tone, a, l, 3);
    }
    /* outer ring, tile, icon */
    squircle_path(c, CX - TILE / 2 - 34, ty - 34, TILE + 68, TILE + 68, TILE_R + 34);
    set_stroke(c, tone, .12, 2, cs);
    CGContextStrokePath(c);
    {
        CGContextSaveGState(c);
        squircle_path(c, CX - TILE / 2, ty, TILE, TILE, TILE_R);
        CGContextClip(c);
        static const double a[] = {.24, .10}, l[] = {0, 1};
        CGGradientRef g = gradient(cs, tone, a, l, 2);
        CGContextDrawLinearGradient(c, g, CGPointMake(0, ty), CGPointMake(0, ty + TILE), 0);
        CGGradientRelease(g);
        CGContextRestoreGState(c);
        squircle_path(c, CX - TILE / 2, ty, TILE, TILE, TILE_R);
        set_stroke(c, tone, .34, 2, cs);
        CGContextStrokePath(c);
    }
    draw_icon(c, cs, sc->icon, CX, icy, 112, tone, 4.5);

    /* text */
    draw_text(c, cs, sc->title, CX, ty + TILE + 120, 66, 0.23, -0.01, 0xF4F5F8, 1);
    unsigned nbody = 0;
    for (unsigned i = 0; i < 2; i++)
        if (sc->body[i]) {
            draw_text(c, cs, sc->body[i], CX, ty + TILE + 190 + 48 * i, 32, 0, -0.01, 0xA3AAB6, 1);
            nbody = i + 1;
        }
    if (has_detail) {
        char chip[128];
        detail_text(r->detail, chip, sizeof chip);
        double tw = text_width(cs, chip, 26, 0.23);
        double w = tw + 56, h = 56, y0 = ty + TILE + 190 + 48 * nbody + 14;
        squircle_path(c, CX - w / 2, y0, w, h, h / 2);
        set_fill(c, 0xFFFFFF, .07, cs);
        CGContextFillPath(c);
        squircle_path(c, CX - w / 2, y0, w, h, h / 2);
        set_stroke(c, 0xFFFFFF, .12, 1.5, cs);
        CGContextStrokePath(c);
        draw_text(c, cs, chip, CX, y0 + h / 2 + 26 * 0.36, 26, 0.23, 0, 0xD9DDE5, 1);
    }
#ifndef __APPLE__
    rs_soft_precise_end(c);
#endif
}

static void draw_shape(CGContextRef c, CGColorSpaceRef cs, const shape *o, unsigned tone, double t)
{
    double e = drift(o, t);
    /* the mockup's pattern mask: full strength in the middle, 85 % at the corners */
    double dx = (o->x - CX) / (CW * .7), dy = (o->y - CH / 2) / (CH * .7);
    double m = 1 - .153 * fmin(1, sqrt(dx * dx + dy * dy));
    unsigned rgb = o->tinted ? tone : 0xFFFFFF;
    double alpha = (o->tinted ? .30 : .10) * m;
    double h = o->size / 2;
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, o->x, o->y);
    CGContextRotateCTM(c, o->rot * M_PI / 180);
    CGContextTranslateCTM(c, o->ax * e, o->ay * e);
    CGContextRotateCTM(c, o->turn * e * M_PI / 180);
    CGContextScaleCTM(c, 1 + .06 * e, 1 + .06 * e);
    set_stroke(c, rgb, alpha, 3, cs);
    switch (o->kind) {
    case SH_SQUIRCLE:
        squircle_path(c, -h, -h, o->size, o->size, o->size * .3);
        CGContextStrokePath(c);
        break;
    case SH_CIRCLE:
        set_fill(c, rgb, alpha, cs);
        CGContextFillEllipseInRect(c, CGRectMake(-h * .55, -h * .55, h * 1.1, h * 1.1));
        break;
    case SH_PLUS:
        line_seg(c, -h * .6, 0, h * .6, 0);
        line_seg(c, 0, -h * .6, 0, h * .6);
        CGContextStrokePath(c);
        break;
    case SH_RING:
        CGContextStrokeEllipseInRect(c, CGRectMake(-h * .8, -h * .8, h * 1.6, h * 1.6));
        break;
    case SH_PILL:
        squircle_path(c, -h, -h * .38, o->size, o->size * .76, o->size * .38);
        CGContextStrokePath(c);
        break;
    }
    CGContextRestoreGState(c);
}

/* ---------------------------------------------------------------- API */

static CGContextRef make_ctx(uint8_t *mem, unsigned w, unsigned h, size_t stride, CGColorSpaceRef cs)
{
    CGContextRef c = CGBitmapContextCreate(mem, w, h, 8, stride, cs,
                                           kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little); /* BGRA */
    if (!c) return NULL;
    CGContextTranslateCTM(c, 0, h); /* y-down canvas of 1920 x 1080 units */
    CGContextScaleCTM(c, w / CW, -(h / CH));
    CGContextSetShouldAntialias(c, true);
    CGContextSetAllowsAntialiasing(c, true);
    CGContextSetShouldSmoothFonts(c, false);
    return c;
}

rs_scr *rs_scr_create(unsigned width, unsigned height)
{
    if (width < 16 || height < 16) return NULL;
    rs_scr *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->w = width;
    r->h = height;
    r->stride = (size_t)width * 4;
    r->base = malloc(r->stride * height);
    r->buf = malloc(r->stride * height);
    r->cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    if (r->base && r->buf && r->cs) {
        r->bctx = make_ctx(r->base, width, height, r->stride, r->cs);
        r->ctx = make_ctx(r->buf, width, height, r->stride, r->cs);
    }
    if (!r->bctx || !r->ctx) {
        rs_scr_destroy(r);
        return NULL;
    }
    r->kind = -1;
    make_shapes();
    return r;
}

void rs_scr_destroy(rs_scr *r)
{
    if (!r) return;
    if (r->ctx) CGContextRelease(r->ctx);
    if (r->bctx) CGContextRelease(r->bctx);
    if (r->cs) CGColorSpaceRelease(r->cs);
    free(r->base);
    free(r->buf);
    free(r);
}

void rs_scr_set(rs_scr *r, rs_screen kind, const char *detail)
{
    if (!r) return;
    if ((unsigned)kind >= RS_SCREEN_COUNT) kind = RS_SCREEN_NO_SIGNAL;
    if (!detail) detail = "";
    if (r->have && r->kind == (int)kind && strcmp(r->detail, detail) == 0) return;
    r->kind = (int)kind;
    snprintf(r->detail, sizeof r->detail, "%s", detail);
    draw_still(r);
    r->have = 1;
}

const uint8_t *rs_scr_frame(rs_scr *r, double t, size_t *stride)
{
    if (!r) return NULL;
    if (!r->have) rs_scr_set(r, RS_SCREEN_CONNECTING, NULL);
    memcpy(r->buf, r->base, r->stride * r->h);
    CGContextRef c = r->ctx;
    unsigned tone = COPY[r->kind].tone;
    for (unsigned i = 0; i < g_nshapes; i++) draw_shape(c, r->cs, &g_shapes[i], tone, t);
    if (COPY[r->kind].icon == ICON_SPINNER) { /* quarter arc turning once every 1.1 s */
        double k = 112 / 48.0, icy = r->tile_y + TILE / 2;
        double a = fmod(t, 1.1) / 1.1 * 2 * M_PI;
        CGContextSaveGState(c);
        CGContextTranslateCTM(c, CX, icy);
        CGContextRotateCTM(c, a);
        set_stroke(c, tone, 1, 4.5, r->cs);
        CGContextAddArc(c, 0, 0, 16 * k, -M_PI / 2, 0, 0);
        CGContextStrokePath(c);
        CGContextRestoreGState(c);
    }
    CGContextFlush(c);
    if (stride) *stride = r->stride;
    return r->buf;
}
