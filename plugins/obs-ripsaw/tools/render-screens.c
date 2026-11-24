/* Renders every status screen to PNG and checks the renderer: shapes, animation, timing.
 * Usage: render-screens OUTDIR   (exit status 0 = all checks passed) */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "screen-render.h"

static int failures = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void save_png(const uint8_t *px, unsigned w, unsigned h, size_t stride, const char *path)
{
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate((void *)px, w, h, 8, stride, cs, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    CGImageRef img = CGBitmapContextCreateImage(c);
    CFStringRef ps = CFStringCreateWithCString(NULL, path, kCFStringEncodingUTF8);
    CFURLRef url = CFURLCreateWithFileSystemPath(NULL, ps, kCFURLPOSIXPathStyle, false);
    CGImageDestinationRef d = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, NULL);
    CGImageDestinationAddImage(d, img, NULL);
    CGImageDestinationFinalize(d);
    CFRelease(d); CFRelease(url); CFRelease(ps); CGImageRelease(img); CGContextRelease(c); CGColorSpaceRelease(cs);
}

static double now_s(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec / 1e9; }

/* brightness (max of R, G, B) at canvas point (x, y) of a 1920 x 1080 frame */
static int lum(const uint8_t *px, size_t stride, unsigned x, unsigned y)
{
    const uint8_t *p = px + y * stride + x * 4;
    int m = p[0];
    if (p[1] > m) m = p[1];
    if (p[2] > m) m = p[2];
    return m;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    const unsigned W = 1920, H = 1080;
    rs_scr *r = rs_scr_create(W, H);
    CHECK(r != NULL);
    if (!r) return 1;
    CHECK(rs_scr_shape_count() == 32);
    static const char *names[RS_SCREEN_COUNT] = {"no-signal", "out-of-range", "connecting", "protected", "no-device"};
    for (int k = 0; k < RS_SCREEN_COUNT; k++) {
        rs_scr_set(r, (rs_screen)k, k == RS_SCREEN_OUT_OF_RANGE ? "Input: 3840x2160p 60 Hz" : NULL);
        size_t stride = 0;
        const uint8_t *px = rs_scr_frame(r, 1.3, &stride);
        CHECK(px && stride == W * 4);
        char path[1024];
        snprintf(path, sizeof path, "%s/%s.png", dir, names[k]);
        save_png(px, W, H, stride, path);
        CHECK(lum(px, stride, 960, 1079) < 40);      /* dark background at the bottom middle */
        int bright = 0;                              /* the title row has near-white text somewhere */
        unsigned ty = (k == RS_SCREEN_OUT_OF_RANGE ? 250 : 290) + 184 + 100;
        for (unsigned x = 500; x < 1420; x++) if (lum(px, stride, x, ty) > 200) bright = 1;
        CHECK(bright);
        CHECK(px[3] == 255 && px[(H - 1) * stride + (W - 1) * 4 + 3] == 255); /* opaque */
    }
    /* animation: frames at different times differ, the same time gives the same frame */
    rs_scr_set(r, RS_SCREEN_NO_SIGNAL, NULL);
    size_t stride;
    static uint8_t a[1920 * 1080 * 4], b[1920 * 1080 * 4];
    memcpy(a, rs_scr_frame(r, 0.0, &stride), sizeof a);
    memcpy(b, rs_scr_frame(r, 2.0, &stride), sizeof b);
    CHECK(memcmp(a, b, sizeof a) != 0);
    memcpy(b, rs_scr_frame(r, 0.0, &stride), sizeof b);
    CHECK(memcmp(a, b, sizeof a) == 0);
    /* the middle (icon and text) does not move */
    int same_middle = 1;
    memcpy(b, rs_scr_frame(r, 3.7, &stride), sizeof b);
    for (unsigned y = 260; y < 760 && same_middle; y++)
        if (memcmp(a + y * stride + 600 * 4, b + y * stride + 600 * 4, 720 * 4) != 0) same_middle = 0;
    CHECK(same_middle);
    /* a frame strip for the motion check */
    for (int i = 0; i < 4; i++) {
        char path[1024];
        snprintf(path, sizeof path, "%s/motion-%d.png", dir, i);
        const uint8_t *px = rs_scr_frame(r, i * 1.5, &stride);
        save_png(px, W, H, stride, path);
    }
    /* speed: one frame must take well under 16.7 ms (60 fps) */
    double t0 = now_s();
    for (int i = 0; i < 300; i++) rs_scr_frame(r, i / 60.0, &stride);
    double per = (now_s() - t0) / 300 * 1000;
    printf("frame time: %.2f ms\n", per);
    CHECK(per < 8.0);
    rs_scr_destroy(r);
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
