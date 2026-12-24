/* A small software version of the CoreGraphics calls that screen-render.c uses, for systems without
 * CoreGraphics (Windows, Linux). Own implementation from the public API's documented behaviour, only
 * the subset needed: affine transforms, anti-aliased path fill and stroke (always round caps and
 * joins), linear and radial gradients, one clip path. Draws into 32-bit BGRA with source-over
 * blending on an opaque background (decision 024). */
#ifndef RS_CG_SOFT_H
#define RS_CG_SOFT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef double CGFloat;
typedef struct { CGFloat x, y; } CGPoint;
typedef struct { CGPoint origin; CGFloat w, h; } CGRect;
typedef struct cg_ctx *CGContextRef;
typedef struct cg_path *CGMutablePathRef;
typedef struct cg_color *CGColorRef;
typedef struct cg_gradient *CGGradientRef;
typedef const char *CGColorSpaceRef; /* everything is sRGB */

#define CGPointZero ((CGPoint){0, 0})
static inline CGPoint CGPointMake(CGFloat x, CGFloat y) { return (CGPoint){x, y}; }
static inline CGRect CGRectMake(CGFloat x, CGFloat y, CGFloat w, CGFloat h) { return (CGRect){{x, y}, w, h}; }

enum { kCGLineCapRound = 1 };
enum { kCGLineJoinRound = 1 };
enum { kCGImageAlphaPremultipliedFirst = 2, kCGBitmapByteOrder32Little = 2 << 12 };
#define kCGColorSpaceSRGB "sRGB"

static inline CGColorSpaceRef CGColorSpaceCreateWithName(const char *n) { return n; }
static inline void CGColorSpaceRelease(CGColorSpaceRef cs) { (void)cs; }

CGColorRef CGColorCreate(CGColorSpaceRef cs, const CGFloat rgba[4]);
void CGColorRelease(CGColorRef c);
CGGradientRef CGGradientCreateWithColorComponents(CGColorSpaceRef cs, const CGFloat *rgba, const CGFloat *loc, size_t n);
void CGGradientRelease(CGGradientRef g);

CGMutablePathRef CGPathCreateMutable(void);
void CGPathRelease(CGMutablePathRef p);
CGPoint CGPathGetCurrentPoint(CGMutablePathRef p);
void CGPathMoveToPoint(CGMutablePathRef p, const void *m, CGFloat x, CGFloat y);
void CGPathAddLineToPoint(CGMutablePathRef p, const void *m, CGFloat x, CGFloat y);
void CGPathAddCurveToPoint(CGMutablePathRef p, const void *m, CGFloat x1, CGFloat y1, CGFloat x2, CGFloat y2, CGFloat x3,
                           CGFloat y3);
void CGPathCloseSubpath(CGMutablePathRef p);

/* mem: h rows of `stride` bytes, top row first, as in CoreGraphics; user space starts y-up. */
CGContextRef CGBitmapContextCreate(void *mem, size_t w, size_t h, size_t bits, size_t stride, CGColorSpaceRef cs, uint32_t info);
void CGContextRelease(CGContextRef c);
static inline void CGContextFlush(CGContextRef c) { (void)c; }
static inline void CGContextSetShouldAntialias(CGContextRef c, bool on) { (void)c; (void)on; }
static inline void CGContextSetAllowsAntialiasing(CGContextRef c, bool on) { (void)c; (void)on; }
static inline void CGContextSetShouldSmoothFonts(CGContextRef c, bool on) { (void)c; (void)on; }

void CGContextSaveGState(CGContextRef c);
void CGContextRestoreGState(CGContextRef c);
void CGContextTranslateCTM(CGContextRef c, CGFloat x, CGFloat y);
void CGContextScaleCTM(CGContextRef c, CGFloat x, CGFloat y);
void CGContextRotateCTM(CGContextRef c, CGFloat a);
void CGContextSetStrokeColorWithColor(CGContextRef c, CGColorRef col);
void CGContextSetFillColorWithColor(CGContextRef c, CGColorRef col);
void CGContextSetLineWidth(CGContextRef c, CGFloat w);
static inline void CGContextSetLineCap(CGContextRef c, int cap) { (void)c; (void)cap; }
static inline void CGContextSetLineJoin(CGContextRef c, int join) { (void)c; (void)join; }

void CGContextMoveToPoint(CGContextRef c, CGFloat x, CGFloat y);
void CGContextAddLineToPoint(CGContextRef c, CGFloat x, CGFloat y);
void CGContextAddCurveToPoint(CGContextRef c, CGFloat x1, CGFloat y1, CGFloat x2, CGFloat y2, CGFloat x3, CGFloat y3);
void CGContextAddArc(CGContextRef c, CGFloat x, CGFloat y, CGFloat r, CGFloat a0, CGFloat a1, int clockwise);
void CGContextAddEllipseInRect(CGContextRef c, CGRect r);
void CGContextAddRect(CGContextRef c, CGRect r);
void CGContextClosePath(CGContextRef c);
void CGContextAddPath(CGContextRef c, CGMutablePathRef p);
void CGContextStrokePath(CGContextRef c);
void CGContextFillPath(CGContextRef c);
void CGContextFillEllipseInRect(CGContextRef c, CGRect r);
void CGContextStrokeEllipseInRect(CGContextRef c, CGRect r);
void CGContextClip(CGContextRef c);
void CGContextDrawLinearGradient(CGContextRef c, CGGradientRef g, CGPoint a, CGPoint b, uint32_t opt);
/* only what screen-render.c needs: same centre, start radius 0 */
void CGContextDrawRadialGradient(CGContextRef c, CGGradientRef g, CGPoint c0, CGFloat r0, CGPoint c1, CGFloat r1, uint32_t opt);

/* Not in CoreGraphics: between these two calls the context draws with full precision; the end rounds once to
 * 8 bits and spreads the rounding error (error diffusion). Without it the faint gradients would show bands,
 * and a regular dither per gradient shows as a checkered grid in OBS's scaled preview (2026-12-24).
 * Everything must be covered by drawing in between: what was in the bitmap before is ignored. */
void rs_soft_precise_begin(CGContextRef c);
void rs_soft_precise_end(CGContextRef c);

/* Text (text-win.c; elsewhere nothing is drawn yet). `bold` 0 = regular, 1 = semibold; kern in ems.
 * Glyph outlines are added to the path of c at (x, y), the baseline start, y pointing down.
 * Returns the width. c == NULL only measures. */
double rs_soft_text(CGContextRef c, const char *utf8, double x, double y, double size, int bold, double kern_em);

#endif
