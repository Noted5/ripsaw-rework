/* Software drawing for the status screens (see cg-soft.h). */
#include "cg-soft.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct { double a, b, c, d, tx, ty; } mat; /* x' = a x + c y + tx, y' = b x + d y + ty */
typedef struct { double x, y; int move; } pt;      /* flattened points; move = starts a subpath */

typedef struct { pt *p; size_t n, cap; double sx, sy; } poly; /* sx, sy: start of the current subpath */

struct cg_path { poly pl; };
struct cg_color { float v[4]; };
struct cg_gradient { size_t n; float c[8][4], loc[8]; };

typedef struct { mat m; float stroke[4], fill[4]; double lw; int clip; } gstate;

struct cg_ctx {
    uint8_t *mem;
    int w, h;
    size_t stride;
    gstate st[8];
    int top;
    poly path;            /* in user coordinates of the time each point was added, already mapped to device */
    double ux, uy;        /* current point in user space */
    double usx, usy;      /* subpath start in user space */
    float *acc;           /* fill accumulation, (w + 2) x h */
    uint8_t *cov, *clip;  /* w x h coverage scratch, clip mask */
    float *hi;            /* w x h x BGR in 0..255 while drawing precisely, else NULL */
};

/* ------------------------------------------------------------ paths (flattened as they are built) */

static void push(poly *p, double x, double y, int move)
{
    if (p->n == p->cap) {
        size_t cap = p->cap ? p->cap * 2 : 256;
        pt *q = realloc(p->p, cap * sizeof *q);
        if (!q) return;
        p->p = q;
        p->cap = cap;
    }
    p->p[p->n++] = (pt){x, y, move};
    if (move) { p->sx = x; p->sy = y; }
}

static void curve_pts(double x0, double y0, double x1, double y1, double x2, double y2, double x3, double y3, double scale,
                      void (*emit)(void *, double, double), void *ctx)
{
    double len = (hypot(x1 - x0, y1 - y0) + hypot(x2 - x1, y2 - y1) + hypot(x3 - x2, y3 - y2)) * scale;
    int n = 2 + (int)(sqrt(len) * 1.5);
    if (n > 64) n = 64;
    for (int i = 1; i <= n; i++) {
        double t = (double)i / n, u = 1 - t;
        double b0 = u * u * u, b1 = 3 * u * u * t, b2 = 3 * u * t * t, b3 = t * t * t;
        emit(ctx, b0 * x0 + b1 * x1 + b2 * x2 + b3 * x3, b0 * y0 + b1 * y1 + b2 * y2 + b3 * y3);
    }
}

static void emit_poly(void *ctx, double x, double y) { push(ctx, x, y, 0); }

CGMutablePathRef CGPathCreateMutable(void) { return calloc(1, sizeof(struct cg_path)); }
void CGPathRelease(CGMutablePathRef p) { if (p) { free(p->pl.p); free(p); } }
CGPoint CGPathGetCurrentPoint(CGMutablePathRef p)
{
    if (!p || !p->pl.n) return CGPointZero;
    return CGPointMake(p->pl.p[p->pl.n - 1].x, p->pl.p[p->pl.n - 1].y);
}
void CGPathMoveToPoint(CGMutablePathRef p, const void *m, CGFloat x, CGFloat y) { (void)m; if (p) push(&p->pl, x, y, 1); }
void CGPathAddLineToPoint(CGMutablePathRef p, const void *m, CGFloat x, CGFloat y) { (void)m; if (p) push(&p->pl, x, y, 0); }
void CGPathAddCurveToPoint(CGMutablePathRef p, const void *m, CGFloat x1, CGFloat y1, CGFloat x2, CGFloat y2, CGFloat x3,
                           CGFloat y3)
{
    (void)m;
    if (!p) return;
    CGPoint q = CGPathGetCurrentPoint(p);
    curve_pts(q.x, q.y, x1, y1, x2, y2, x3, y3, 1, emit_poly, &p->pl);
}
void CGPathCloseSubpath(CGMutablePathRef p) { if (p && p->pl.n) push(&p->pl, p->pl.sx, p->pl.sy, 0); }

/* ------------------------------------------------------------ colours and gradients */

CGColorRef CGColorCreate(CGColorSpaceRef cs, const CGFloat rgba[4])
{
    (void)cs;
    CGColorRef c = malloc(sizeof *c);
    if (c) for (int i = 0; i < 4; i++) c->v[i] = (float)rgba[i];
    return c;
}
void CGColorRelease(CGColorRef c) { free(c); }

CGGradientRef CGGradientCreateWithColorComponents(CGColorSpaceRef cs, const CGFloat *rgba, const CGFloat *loc, size_t n)
{
    (void)cs;
    CGGradientRef g = calloc(1, sizeof *g);
    if (!g) return NULL;
    g->n = n > 8 ? 8 : n;
    for (size_t i = 0; i < g->n; i++) {
        for (int k = 0; k < 4; k++) g->c[i][k] = (float)rgba[4 * i + (size_t)k];
        g->loc[i] = (float)loc[i];
    }
    return g;
}
void CGGradientRelease(CGGradientRef g) { free(g); }

static void grad_at(const struct cg_gradient *g, float t, float out[4])
{
    size_t i = 0;
    while (i + 2 < g->n && t > g->loc[i + 1]) i++;
    float span = g->loc[i + 1] - g->loc[i], u = span > 0 ? (t - g->loc[i]) / span : 0;
    u = u < 0 ? 0 : u > 1 ? 1 : u;
    for (int k = 0; k < 4; k++) out[k] = g->c[i][k] + (g->c[i + 1][k] - g->c[i][k]) * u;
}

/* ------------------------------------------------------------ context and transforms */

CGContextRef CGBitmapContextCreate(void *mem, size_t w, size_t h, size_t bits, size_t stride, CGColorSpaceRef cs, uint32_t info)
{
    (void)cs;
    if (!mem || bits != 8 || w > 16384 || h > 16384 || info != (kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little))
        return NULL;
    CGContextRef c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->mem = mem;
    c->w = (int)w;
    c->h = (int)h;
    c->stride = stride;
    c->acc = calloc((w + 2) * h, sizeof *c->acc);
    c->cov = calloc(w * h, 1);
    c->clip = calloc(w * h, 1);
    if (!c->acc || !c->cov || !c->clip) { CGContextRelease(c); return NULL; }
    c->st[0].m = (mat){1, 0, 0, -1, 0, (double)h}; /* y-up user space, top row first in memory */
    c->st[0].lw = 1;
    return c;
}

void CGContextRelease(CGContextRef c)
{
    if (!c) return;
    free(c->path.p);
    free(c->acc);
    free(c->cov);
    free(c->clip);
    free(c->hi);
    free(c);
}

static gstate *gs(CGContextRef c) { return &c->st[c->top]; }

void CGContextSaveGState(CGContextRef c) { if (c->top < 7) { c->st[c->top + 1] = c->st[c->top]; c->top++; } }
void CGContextRestoreGState(CGContextRef c) { if (c->top > 0) c->top--; }

static void concat(CGContextRef c, mat n) /* new = n then current */
{
    mat m = gs(c)->m;
    gs(c)->m = (mat){n.a * m.a + n.b * m.c, n.a * m.b + n.b * m.d, n.c * m.a + n.d * m.c, n.c * m.b + n.d * m.d,
                     n.tx * m.a + n.ty * m.c + m.tx, n.tx * m.b + n.ty * m.d + m.ty};
}
void CGContextTranslateCTM(CGContextRef c, CGFloat x, CGFloat y) { concat(c, (mat){1, 0, 0, 1, x, y}); }
void CGContextScaleCTM(CGContextRef c, CGFloat x, CGFloat y) { concat(c, (mat){x, 0, 0, y, 0, 0}); }
void CGContextRotateCTM(CGContextRef c, CGFloat a) { concat(c, (mat){cos(a), sin(a), -sin(a), cos(a), 0, 0}); }

void CGContextSetStrokeColorWithColor(CGContextRef c, CGColorRef col) { if (col) memcpy(gs(c)->stroke, col->v, sizeof col->v); }
void CGContextSetFillColorWithColor(CGContextRef c, CGColorRef col) { if (col) memcpy(gs(c)->fill, col->v, sizeof col->v); }
void CGContextSetLineWidth(CGContextRef c, CGFloat w) { gs(c)->lw = w; }

static double ctm_scale(CGContextRef c) { mat m = gs(c)->m; return sqrt(fabs(m.a * m.d - m.b * m.c)); }

/* ------------------------------------------------------------ building the context's path */

static void add_dev(CGContextRef c, double x, double y, int move)
{
    mat m = gs(c)->m;
    push(&c->path, m.a * x + m.c * y + m.tx, m.b * x + m.d * y + m.ty, move);
    c->ux = x;
    c->uy = y;
    if (move) { c->usx = x; c->usy = y; }
}
static void emit_ctx(void *ctx, double x, double y) { add_dev(ctx, x, y, 0); }

void CGContextMoveToPoint(CGContextRef c, CGFloat x, CGFloat y) { add_dev(c, x, y, 1); }
void CGContextAddLineToPoint(CGContextRef c, CGFloat x, CGFloat y) { add_dev(c, x, y, 0); }
void CGContextAddCurveToPoint(CGContextRef c, CGFloat x1, CGFloat y1, CGFloat x2, CGFloat y2, CGFloat x3, CGFloat y3)
{
    curve_pts(c->ux, c->uy, x1, y1, x2, y2, x3, y3, ctm_scale(c), emit_ctx, c);
}
void CGContextClosePath(CGContextRef c) { add_dev(c, c->usx, c->usy, 0); }

void CGContextAddArc(CGContextRef c, CGFloat x, CGFloat y, CGFloat r, CGFloat a0, CGFloat a1, int clockwise)
{
    double sweep = a1 - a0;
    if (clockwise) while (sweep > 0) sweep -= 2 * M_PI;
    else while (sweep < 0) sweep += 2 * M_PI;
    int n = 4 + (int)(fabs(sweep) * sqrt(r * ctm_scale(c)) * 1.5);
    if (n > 128) n = 128;
    for (int i = 0; i <= n; i++) {
        double a = a0 + sweep * i / n;
        add_dev(c, x + r * cos(a), y + r * sin(a), i == 0 && c->path.n == 0);
    }
}
void CGContextAddEllipseInRect(CGContextRef c, CGRect r)
{
    double rx = r.w / 2, ry = r.h / 2, cx = r.origin.x + rx, cy = r.origin.y + ry;
    int n = 12 + (int)(sqrt(fmax(rx, ry) * ctm_scale(c)) * 9);
    if (n > 128) n = 128;
    for (int i = 0; i < n; i++) add_dev(c, cx + rx * cos(2 * M_PI * i / n), cy + ry * sin(2 * M_PI * i / n), i == 0);
    CGContextClosePath(c);
}
void CGContextAddRect(CGContextRef c, CGRect r)
{
    add_dev(c, r.origin.x, r.origin.y, 1);
    add_dev(c, r.origin.x + r.w, r.origin.y, 0);
    add_dev(c, r.origin.x + r.w, r.origin.y + r.h, 0);
    add_dev(c, r.origin.x, r.origin.y + r.h, 0);
    CGContextClosePath(c);
}
void CGContextAddPath(CGContextRef c, CGMutablePathRef p)
{
    if (p) for (size_t i = 0; i < p->pl.n; i++) add_dev(c, p->pl.p[i].x, p->pl.p[i].y, p->pl.p[i].move);
}

/* ------------------------------------------------------------ rasterising */

typedef struct { int x0, y0, x1, y1; } box; /* x1, y1 exclusive */

static int clampi(double v, int hi) { return v < 0 ? 0 : v > hi ? hi : (int)v; }

static box path_box(CGContextRef c, double pad)
{
    double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
    for (size_t i = 0; i < c->path.n; i++) {
        pt p = c->path.p[i];
        x0 = fmin(x0, p.x); x1 = fmax(x1, p.x); y0 = fmin(y0, p.y); y1 = fmax(y1, p.y);
    }
    return (box){clampi(floor(x0 - pad), c->w), clampi(floor(y0 - pad), c->h), clampi(ceil(x1 + pad) + 1, c->w),
                 clampi(ceil(y1 + pad) + 1, c->h)};
}

/* source-over of colour rgb with coverage a on one pixel */
static inline void blend_px(CGContextRef c, int x, int y, const float *rgb, float a)
{
    if (c->hi) {
        float *d = c->hi + 3 * ((size_t)y * (size_t)c->w + (size_t)x);
        for (int k = 0; k < 3; k++) d[k] += (rgb[2 - k] * 255.0f - d[k]) * a;
        return;
    }
    uint8_t *d = c->mem + (size_t)y * c->stride + 4 * (size_t)x;
    for (int k = 0; k < 3; k++) d[k] = (uint8_t)((float)d[k] + (rgb[2 - k] * 255.0f - (float)d[k]) * a + 0.5f);
    d[3] = 255;
}

void rs_soft_precise_begin(CGContextRef c)
{
    free(c->hi);
    c->hi = calloc((size_t)c->w * (size_t)c->h * 3, sizeof *c->hi); /* NULL: plain 8-bit drawing, only bands */
}

/* Floyd-Steinberg error diffusion, alternating direction per row, with a slightly random threshold so that
 * flat areas don't form worm-like patterns. */
void rs_soft_precise_end(CGContextRef c)
{
    if (!c->hi) return;
    uint32_t seed = 1;
    for (int y = 0; y < c->h; y++) {
        int dir = y & 1 ? -1 : 1;
        float *row = c->hi + 3 * (size_t)y * (size_t)c->w, *below = y + 1 < c->h ? row + 3 * (size_t)c->w : NULL;
        for (int i = 0; i < c->w; i++) {
            int x = dir > 0 ? i : c->w - 1 - i, nx = x + dir, px = x - dir;
            int has_n = nx >= 0 && nx < c->w, has_p = px >= 0 && px < c->w;
            uint8_t *d = c->mem + (size_t)y * c->stride + 4 * (size_t)x;
            for (int k = 0; k < 3; k++) {
                seed = seed * 1664525u + 1013904223u;
                float v = row[3 * x + k], jitter = ((float)(seed >> 16) / 65536.0f - 0.5f) * 0.6f;
                float q = floorf(v + 0.5f + jitter);
                q = q < 0 ? 0 : q > 255 ? 255 : q;
                d[k] = (uint8_t)q;
                float e = v - q;
                e = e < -1 ? -1 : e > 1 ? 1 : e;
                if (has_n) row[3 * nx + k] += e * (7.0f / 16);
                if (below) {
                    if (has_p) below[3 * px + k] += e * (3.0f / 16);
                    below[3 * x + k] += e * (5.0f / 16);
                    if (has_n) below[3 * nx + k] += e * (1.0f / 16);
                }
            }
            d[3] = 255;
        }
    }
    free(c->hi);
    c->hi = NULL;
}

/* Paints colour rgba through c->cov (and the clip) inside b, then clears cov there. */
static void paint_cov(CGContextRef c, box b, const float rgba[4])
{
    for (int y = b.y0; y < b.y1; y++) {
        uint8_t *cov = c->cov + (size_t)y * (size_t)c->w;
        const uint8_t *cl = c->clip + (size_t)y * (size_t)c->w;
        for (int x = b.x0; x < b.x1; x++) {
            if (!cov[x]) continue;
            float a = rgba[3] * (float)cov[x] / 255.0f;
            cov[x] = 0;
            if (gs(c)->clip) a *= (float)cl[x] / 255.0f;
            blend_px(c, x, y, rgba, a);
        }
    }
}

/* Exact signed-area accumulation of one edge (y clipped to the image, x clamped: left of the image
 * counts fully, right of it not at all). */
static void fill_edge(CGContextRef c, double x0, double y0, double x1, double y1)
{
    if (y0 == y1) return;
    double dir = 1;
    if (y0 > y1) { double t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; dir = -1; }
    double dxdy = (x1 - x0) / (y1 - y0);
    if (y0 < 0) { x0 -= y0 * dxdy; y0 = 0; }
    if (y1 > c->h) y1 = c->h;
    double x = x0;
    for (int y = (int)y0; y < c->h && y < y1; y++) {
        float *row = c->acc + (size_t)y * (size_t)(c->w + 2);
        double ya = y > y0 ? y : y0, yb = y + 1 < y1 ? y + 1 : y1, dy = yb - ya;
        if (dy <= 0) continue;
        double xn = x + dxdy * dy, d = dy * dir;
        double lo = x < xn ? x : xn, hi = x < xn ? xn : x;
        x = xn;
        lo = lo < 0 ? 0 : lo > c->w ? c->w : lo;
        hi = hi < 0 ? 0 : hi > c->w ? c->w : hi;
        int i0 = (int)lo, i1 = (int)ceil(hi);
        if (i1 <= i0 + 1) { /* inside one pixel column */
            double mid = (lo + hi) / 2 - i0;
            row[i0] += (float)(d * (1 - mid));
            row[i0 + 1] += (float)(d * mid);
        } else { /* spread over several columns: area to the right of the edge, pixel by pixel */
            double inv = 1 / (hi - lo), prev = 0;
            for (int i = i0; i <= i1; i++) {
                /* mean over the pixel [i, i+1) of the share of the edge that lies left of the point */
                double a = i < lo ? lo : i, b = i + 1 > hi ? hi : i + 1, area = 0;
                if (b > a) area = ((a - lo) + (b - lo)) / 2 * inv * (b - a);
                if (i + 1 > hi) area += (i + 1) - (hi > i ? hi : i);
                row[i] += (float)(d * (area - prev));
                prev = area;
            }
            if (prev < 1) row[i1 + 1 <= c->w + 1 ? i1 + 1 : c->w + 1] += (float)(d * (1 - prev));
        }
    }
}

/* Non-zero fill of the path into cov; returns the touched box. */
static box fill_cov(CGContextRef c)
{
    box b = path_box(c, 0);
    double px = 0, py = 0, sx = 0, sy = 0;
    for (size_t i = 0; i <= c->path.n; i++) {
        if (i == c->path.n || c->path.p[i].move) { /* close the previous subpath */
            if (i) fill_edge(c, px, py, sx, sy);
            if (i == c->path.n) break;
            px = sx = c->path.p[i].x;
            py = sy = c->path.p[i].y;
            continue;
        }
        fill_edge(c, px, py, c->path.p[i].x, c->path.p[i].y);
        px = c->path.p[i].x;
        py = c->path.p[i].y;
    }
    for (int y = b.y0; y < b.y1; y++) {
        float *row = c->acc + (size_t)y * (size_t)(c->w + 2), sum = 0;
        uint8_t *cov = c->cov + (size_t)y * (size_t)c->w;
        for (int x = b.x0; x < b.x1; x++) {
            sum += row[x];
            float v = fabsf(sum);
            cov[x] = (uint8_t)((v > 1 ? 1 : v) * 255.0f + 0.5f);
        }
        memset(row + b.x0, 0, (size_t)(c->w + 2 - b.x0) * sizeof *row);
    }
    return b;
}

/* Stroke = everything within half a line width of a segment: round caps and joins come for free. */
static box stroke_cov(CGContextRef c)
{
    float half = (float)(gs(c)->lw * ctm_scale(c) / 2);
    box all = path_box(c, half + 1);
    for (size_t i = 1; i < c->path.n; i++) {
        pt p = c->path.p[i - 1], q = c->path.p[i];
        if (q.move) continue;
        double pad = half + 1;
        int x0 = clampi(floor(fmin(p.x, q.x) - pad), c->w), x1 = clampi(ceil(fmax(p.x, q.x) + pad), c->w);
        int y0 = clampi(floor(fmin(p.y, q.y) - pad), c->h), y1 = clampi(ceil(fmax(p.y, q.y) + pad), c->h);
        float dx = (float)(q.x - p.x), dy = (float)(q.y - p.y), l2 = dx * dx + dy * dy, inv = l2 > 0 ? 1 / l2 : 0;
        for (int y = y0; y < y1; y++) {
            uint8_t *cov = c->cov + (size_t)y * (size_t)c->w;
            float ry = (float)y + 0.5f - (float)p.y;
            for (int x = x0; x < x1; x++) {
                float rx = (float)x + 0.5f - (float)p.x, t = (rx * dx + ry * dy) * inv;
                t = t < 0 ? 0 : t > 1 ? 1 : t;
                float ex = rx - t * dx, ey = ry - t * dy, d2 = ex * ex + ey * ey, lim = half + 0.5f;
                if (d2 >= lim * lim) continue;
                float v = lim - sqrtf(d2);
                uint8_t k = (uint8_t)((v > 1 ? 1 : v) * 255.0f + 0.5f);
                if (k > cov[x]) cov[x] = k;
            }
        }
    }
    return all;
}

void CGContextStrokePath(CGContextRef c)
{
    if (c->path.n) paint_cov(c, stroke_cov(c), gs(c)->stroke);
    c->path.n = 0;
}
void CGContextFillPath(CGContextRef c)
{
    if (c->path.n) paint_cov(c, fill_cov(c), gs(c)->fill);
    c->path.n = 0;
}
void CGContextFillEllipseInRect(CGContextRef c, CGRect r) { c->path.n = 0; CGContextAddEllipseInRect(c, r); CGContextFillPath(c); }
void CGContextStrokeEllipseInRect(CGContextRef c, CGRect r) { c->path.n = 0; CGContextAddEllipseInRect(c, r); CGContextStrokePath(c); }

void CGContextClip(CGContextRef c) /* one level: replaces the clip until RestoreGState */
{
    memset(c->clip, 0, (size_t)c->w * (size_t)c->h);
    if (c->path.n) {
        box b = fill_cov(c);
        for (int y = b.y0; y < b.y1; y++) {
            size_t o = (size_t)y * (size_t)c->w + (size_t)b.x0, n = (size_t)(b.x1 > b.x0 ? b.x1 - b.x0 : 0);
            memcpy(c->clip + o, c->cov + o, n);
            memset(c->cov + o, 0, n);
        }
    }
    c->path.n = 0;
    gs(c)->clip = 1;
}

static void grad_px(CGContextRef c, int x, int y, const float col[4])
{
    float a = col[3];
    if (gs(c)->clip) a *= (float)c->clip[(size_t)y * (size_t)c->w + (size_t)x] / 255.0f;
    if (a > 0) blend_px(c, x, y, col, a);
}

static mat invert(mat m)
{
    double det = m.a * m.d - m.b * m.c;
    if (det == 0) return (mat){0, 0, 0, 0, 0, 0};
    double i = 1 / det;
    return (mat){m.d * i, -m.b * i, -m.c * i, m.a * i, (m.c * m.ty - m.d * m.tx) * i, (m.b * m.tx - m.a * m.ty) * i};
}

void CGContextDrawLinearGradient(CGContextRef c, CGGradientRef g, CGPoint a, CGPoint b, uint32_t opt)
{
    (void)opt;
    if (!g) return;
    mat m = invert(gs(c)->m);
    double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
    if (l2 == 0) return;
    for (int y = 0; y < c->h; y++)
        for (int x = 0; x < c->w; x++) {
            if (gs(c)->clip && !c->clip[(size_t)y * (size_t)c->w + (size_t)x]) continue;
            double px = x + .5, py = y + .5, ux = m.a * px + m.c * py + m.tx, uy = m.b * px + m.d * py + m.ty;
            double t = ((ux - a.x) * dx + (uy - a.y) * dy) / l2;
            if (t < 0 || t > 1) continue;
            float col[4];
            grad_at(g, (float)t, col);
            grad_px(c, x, y, col);
        }
}

void CGContextDrawRadialGradient(CGContextRef c, CGGradientRef g, CGPoint c0, CGFloat r0, CGPoint c1, CGFloat r1, uint32_t opt)
{
    (void)c0; (void)r0; (void)opt;
    if (!g || r1 <= 0) return;
    mat m = invert(gs(c)->m);
    for (int y = 0; y < c->h; y++)
        for (int x = 0; x < c->w; x++) {
            double px = x + .5, py = y + .5, ux = m.a * px + m.c * py + m.tx - c1.x, uy = m.b * px + m.d * py + m.ty - c1.y;
            double t2 = (ux * ux + uy * uy) / (r1 * r1);
            if (t2 >= 1) continue;
            float col[4];
            grad_at(g, (float)sqrt(t2), col);
            grad_px(c, x, y, col);
        }
}

#ifndef _WIN32
double rs_soft_text(CGContextRef c, const char *utf8, double x, double y, double size, int bold, double kern_em)
{
    (void)c; (void)utf8; (void)x; (void)y; (void)size; (void)bold; (void)kern_em;
    return 0; /* no text yet on Linux: only the drawing tests run there */
}
#endif
