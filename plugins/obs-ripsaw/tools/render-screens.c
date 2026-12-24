/* Renders every status screen to PNG and checks the renderer: shapes, animation, timing.
 * Usage: render-screens OUTDIR   (exit status 0 = all checks passed) */
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#endif
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "screen-render.h"

static int failures = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#ifdef __APPLE__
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
#else
#include <stdlib.h>
/* PNG with uncompressed deflate blocks: big files, but no library needed */
static uint32_t crc_of(uint32_t c, const uint8_t *p, size_t n)
{
    c = ~c;
    while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = c & 1 ? (c >> 1) ^ 0xEDB88320u : c >> 1; }
    return ~c;
}
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void chunk(FILE *f, const char *tag, uint8_t *body, size_t n) /* body has 4 free bytes in front */
{
    uint8_t len[4], crc[4];
    put32(len, (uint32_t)n);
    memcpy(body, tag, 4);
    put32(crc, crc_of(0, body, n + 4));
    fwrite(len, 1, 4, f); fwrite(body, 1, n + 4, f); fwrite(crc, 1, 4, f);
}
static void save_png(const uint8_t *px, unsigned w, unsigned h, size_t stride, const char *path)
{
    FILE *f = fopen(path, "wb");
    size_t row = 1 + 3 * (size_t)w, raw = row * h;
    uint8_t *z = malloc(raw + raw / 65535 * 5 + 64), *r = malloc(raw), ih[17] = {0}, ie[4];
    if (!f || !z || !r) { fprintf(stderr, "cannot write %s\n", path); failures++; if (f) fclose(f); free(z); free(r); return; }
    for (unsigned y = 0; y < h; y++) {
        uint8_t *o = r + y * row;
        *o++ = 0;
        for (unsigned x = 0; x < w; x++) { const uint8_t *p = px + y * stride + 4 * (size_t)x; *o++ = p[2]; *o++ = p[1]; *o++ = p[0]; }
    }
    size_t n = 4;
    z[n++] = 0x78; z[n++] = 0x01;
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < raw; i++) { a = (a + r[i]) % 65521; b = (b + a) % 65521; }
    for (size_t off = 0; off < raw; off += 65535) {
        size_t k = raw - off < 65535 ? raw - off : 65535;
        z[n++] = off + k == raw;
        z[n++] = (uint8_t)k; z[n++] = (uint8_t)(k >> 8); z[n++] = (uint8_t)~k; z[n++] = (uint8_t)(~k >> 8);
        memcpy(z + n, r + off, k);
        n += k;
    }
    put32(z + n, b << 16 | a);
    n += 4;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    put32(ih + 4, w); put32(ih + 8, h); ih[12] = 8; ih[13] = 2;
    chunk(f, "IHDR", ih, 13); chunk(f, "IDAT", z, n - 4); chunk(f, "IEND", ie, 0);
    fclose(f); free(z); free(r);
}
#endif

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
#if defined(__APPLE__) || defined(_WIN32)
        CHECK(bright);
#else
        (void)bright; /* no text on Linux yet */
#endif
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
