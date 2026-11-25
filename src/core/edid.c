/* "Ripsaw rework" EDID builder. Implements docs/protocol-spec.md §3.1 from public EDID 1.3 and
 * CEA-861 / HDMI 1.4 layouts. Every value here is chosen in that section; nothing is copied. */
#include "edid.h"

#include <CommonCrypto/CommonDigest.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "bringup.h"

typedef struct {
    unsigned clk_10khz, hact, hblank, hfront, hsync, vact, vblank, vfront, vsync;
} dtd_timing;

/* CEA-861 timings for VIC 16 (1080p60) and VIC 4 (720p60), both +H/+V sync. */
static const dtd_timing T1080P60 = {14850, 1920, 280, 88, 44, 1080, 45, 4, 5};
static const dtd_timing T720P60 = {7425, 1280, 370, 110, 40, 720, 30, 5, 5};

#define IMG_W_MM 1600u /* image size reported in the DTDs (a 16:9 TV) */
#define IMG_H_MM 900u

static void put_dtd(uint8_t *d, const dtd_timing *t)
{
    d[0] = (uint8_t)(t->clk_10khz & 0xff);
    d[1] = (uint8_t)(t->clk_10khz >> 8);
    d[2] = (uint8_t)(t->hact & 0xff);
    d[3] = (uint8_t)(t->hblank & 0xff);
    d[4] = (uint8_t)(((t->hact >> 8) << 4) | (t->hblank >> 8));
    d[5] = (uint8_t)(t->vact & 0xff);
    d[6] = (uint8_t)(t->vblank & 0xff);
    d[7] = (uint8_t)(((t->vact >> 8) << 4) | (t->vblank >> 8));
    d[8] = (uint8_t)(t->hfront & 0xff);
    d[9] = (uint8_t)(t->hsync & 0xff);
    d[10] = (uint8_t)(((t->vfront & 0xf) << 4) | (t->vsync & 0xf));
    d[11] = (uint8_t)((((t->hfront >> 8) & 3) << 6) | (((t->hsync >> 8) & 3) << 4) |
                      (((t->vfront >> 4) & 3) << 2) | ((t->vsync >> 4) & 3));
    d[12] = (uint8_t)(IMG_W_MM & 0xff);
    d[13] = (uint8_t)(IMG_H_MM & 0xff);
    d[14] = (uint8_t)(((IMG_W_MM >> 8) << 4) | (IMG_H_MM >> 8));
    d[15] = 0;
    d[16] = 0;
    d[17] = 0x1E; /* progressive, digital separate sync, +V, +H */
}

static void put_text(uint8_t *d, uint8_t tag, const char *s)
{
    memset(d, 0, 5);
    d[3] = tag;
    size_t n = strlen(s);
    if (n > 13) n = 13;
    memcpy(d + 5, s, n);
    if (n < 13) {
        d[5 + n] = 0x0A;
        for (size_t i = n + 1; i < 13; i++) d[5 + i] = 0x20;
    }
}

static unsigned chroma10(double v) { return (unsigned)lround(v * 1024.0); }

static void checksum(uint8_t *blk)
{
    unsigned sum = 0;
    for (int i = 0; i < 127; i++) sum += blk[i];
    blk[127] = (uint8_t)((256u - (sum & 0xffu)) & 0xffu);
}

void rs_edid_rework_build(uint8_t out[256])
{
    memset(out, 0, 256);
    uint8_t *b = out;
    static const uint8_t hdr[8] = {0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00};
    memcpy(b, hdr, 8);
    /* maker "RSW": 5-bit letters (A = 1), big-endian */
    unsigned id = ((unsigned)('R' - '@') << 10) | ((unsigned)('S' - '@') << 5) | (unsigned)('W' - '@');
    b[8] = (uint8_t)(id >> 8);
    b[9] = (uint8_t)(id & 0xff);
    b[10] = 0x01; /* product code 0x0001 (little-endian) */
    b[11] = 0x00;
    /* serial 0 (bytes 12-15) */
    b[16] = 48;          /* week of manufacture */
    b[17] = 2026 - 1990; /* year */
    b[18] = 1;           /* EDID 1.3 */
    b[19] = 3;
    b[20] = 0x80; /* digital input */
    b[21] = 160;  /* screen size, cm */
    b[22] = 90;
    b[23] = 120; /* gamma 2.2: (2.2 * 100) - 100 */
    b[24] = 0x0A; /* RGB colour display, preferred timing is the first DTD */
    /* BT.709 / sRGB primaries and D65 white */
    unsigned rx = chroma10(0.640), ry = chroma10(0.330), gx = chroma10(0.300), gy = chroma10(0.600);
    unsigned bx = chroma10(0.150), by = chroma10(0.060), wx = chroma10(0.3127), wy = chroma10(0.3290);
    b[25] = (uint8_t)(((rx & 3) << 6) | ((ry & 3) << 4) | ((gx & 3) << 2) | (gy & 3));
    b[26] = (uint8_t)(((bx & 3) << 6) | ((by & 3) << 4) | ((wx & 3) << 2) | (wy & 3));
    b[27] = (uint8_t)(rx >> 2);
    b[28] = (uint8_t)(ry >> 2);
    b[29] = (uint8_t)(gx >> 2);
    b[30] = (uint8_t)(gy >> 2);
    b[31] = (uint8_t)(bx >> 2);
    b[32] = (uint8_t)(by >> 2);
    b[33] = (uint8_t)(wx >> 2);
    b[34] = (uint8_t)(wy >> 2);
    b[35] = 0x20; /* established timing: 640x480 at 60 Hz */
    b[36] = 0x00;
    b[37] = 0x00;
    /* standard timings: 1920x1080 and 1280x720 at 60 Hz (16:9), the rest unused */
    static const uint8_t std[16] = {0xD1, 0xC0, 0x81, 0xC0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    memcpy(b + 38, std, 16);
    put_dtd(b + 54, &T1080P60);
    put_dtd(b + 72, &T720P60);
    /* range limits: V 23-61 Hz, H 15-68 kHz, pixel clock up to 150 MHz, no GTF */
    uint8_t *r = b + 90;
    r[3] = 0xFD;
    r[5] = 23;
    r[6] = 61;
    r[7] = 15;
    r[8] = 68;
    r[9] = 15;
    r[10] = 0x00;
    r[11] = 0x0A;
    for (int i = 12; i < 18; i++) r[i] = 0x20;
    put_text(b + 108, 0xFC, "Ripsaw rework");
    b[126] = 1; /* one extension */
    checksum(b);

    /* CEA-861 extension, revision 3 */
    uint8_t *x = out + 128;
    x[0] = 0x02;
    x[1] = 0x03;
    x[3] = 0x70 | 1; /* basic audio, YCbCr 4:4:4 and 4:2:2, one native DTD; no underscan */
    size_t i = 4;
    /* video: 1080p 60 (native) / 50 / 30 / 25 / 24; 720p 60 / 50 / 30 / 25; 480p and 576p
     * (4:3 and 16:9); VGA. Progressive only. 14 entries keep the HDMI block's physical address
     * at byte 0x9F, where batch E's approved E-SPA write points. */
    static const uint8_t vics[] = {0x80 | 16, 31, 34, 33, 32, 4, 19, 62, 61, 2, 3, 17, 18, 1};
    x[i++] = (uint8_t)((2u << 5) | sizeof vics);
    memcpy(x + i, vics, sizeof vics);
    i += sizeof vics;
    /* audio: linear PCM, 2 channels, 32 / 44.1 / 48 kHz, 16-bit */
    static const uint8_t adb[] = {(1u << 5) | 3, 0x09, 0x07, 0x01};
    memcpy(x + i, adb, sizeof adb);
    i += sizeof adb;
    /* speakers: front left and right */
    static const uint8_t sadb[] = {(4u << 5) | 3, 0x01, 0x00, 0x00};
    memcpy(x + i, sadb, sizeof sadb);
    i += sizeof sadb;
    /* HDMI 1.4 block: physical address 1.0.0.0, no deep colour, max TMDS 150 MHz, content type
     * "game" supported, no latency fields */
    static const uint8_t vsdb[] = {(3u << 5) | 8, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x00, 150 / 5, 0x08};
    memcpy(x + i, vsdb, sizeof vsdb);
    i += sizeof vsdb;
    /* video capability: RGB and YCbCr quantization range selectable (QS = QY = 1) */
    static const uint8_t vcdb[] = {(7u << 5) | 2, 0x00, 0xC0};
    memcpy(x + i, vcdb, sizeof vcdb);
    i += sizeof vcdb;
    x[2] = (uint8_t)i; /* no DTDs in the extension: padding follows */
    checksum(x);
}

rs_edid_kind rs_edid_identify(const uint8_t *edid, size_t len)
{
    if (edid == NULL || len != 256) return RS_EDID_UNKNOWN;
    unsigned char md[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(edid, (CC_LONG)len, md);
    char hex[2 * CC_SHA256_DIGEST_LENGTH + 1];
    for (int k = 0; k < CC_SHA256_DIGEST_LENGTH; k++) snprintf(hex + 2 * k, 3, "%02x", md[k]);
    if (strcmp(hex, RS_RIPSAW_EDID_SHA256) == 0) return RS_EDID_RAZER;
    if (strcmp(hex, RS_REWORK_EDID_SHA256) == 0) return RS_EDID_REWORK;
    return RS_EDID_UNKNOWN;
}

const char *rs_edid_kind_name(rs_edid_kind k)
{
    switch (k) {
    case RS_EDID_RAZER: return "Razer original";
    case RS_EDID_REWORK: return "Ripsaw rework";
    default: return "unknown";
    }
}
