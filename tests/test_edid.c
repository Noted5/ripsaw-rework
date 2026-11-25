/* "Ripsaw rework" EDID (src/core/edid.c, spec §3.1): decoded back independently of the builder. */
#include <stdio.h>
#include <string.h>

#include "allowlist.h"
#include "batch.h"
#include "bringup.h"
#include "edid.h"
#include "mode.h"
#include "tx.h"

static int failures = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* CEA-861 VICs the card can capture (FPGA codes exist), progressive only */
static const struct { unsigned vic, w, h, fps; } KNOWN[] = {
    {1, 640, 480, 60},   {2, 720, 480, 60},   {3, 720, 480, 60},   {4, 1280, 720, 60},
    {16, 1920, 1080, 60}, {17, 720, 576, 50}, {18, 720, 576, 50},  {19, 1280, 720, 50},
    {31, 1920, 1080, 50}, {32, 1920, 1080, 24}, {33, 1920, 1080, 25}, {34, 1920, 1080, 30},
    {60, 1280, 720, 24}, {61, 1280, 720, 25}, {62, 1280, 720, 30},
};

static int known_vic(unsigned vic)
{
    for (size_t i = 0; i < sizeof KNOWN / sizeof KNOWN[0]; i++) {
        if (KNOWN[i].vic != vic) continue;
        rs_mode m = {KNOWN[i].w, KNOWN[i].h, 0, 0, 0, 0, KNOWN[i].fps, 0};
        uint8_t res, fr;
        return rs_mode_fpga_codes(&m, &res, &fr) == 0;
    }
    return 0;
}

static int sum_ok(const uint8_t *blk)
{
    unsigned s = 0;
    for (int i = 0; i < 128; i++) s += blk[i];
    return (s & 0xff) == 0;
}

static void check_dtd(const uint8_t *d, unsigned want_w, unsigned want_h)
{
    unsigned clk = (unsigned)(d[0] | d[1] << 8);
    unsigned w = d[2] | (unsigned)(d[4] >> 4) << 8, h = d[5] | (unsigned)(d[7] >> 4) << 8;
    CHECK(clk > 0 && clk <= 15000); /* at most 150 MHz */
    CHECK(w == want_w && h == want_h);
    CHECK((d[17] & 0x80) == 0); /* not interlaced */
}

int main(void)
{
    uint8_t e[256], e2[256];
    rs_edid_rework_build(e);
    rs_edid_rework_build(e2);
    CHECK(memcmp(e, e2, 256) == 0); /* deterministic */

    /* base block */
    static const uint8_t hdr[8] = {0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0};
    CHECK(memcmp(e, hdr, 8) == 0);
    CHECK(sum_ok(e) && sum_ok(e + 128));
    char maker[4] = {(char)('@' + ((e[8] >> 2) & 31)), (char)('@' + (((e[8] & 3) << 3) | (e[9] >> 5))),
                     (char)('@' + (e[9] & 31)), 0};
    CHECK(strcmp(maker, "RSW") == 0);
    CHECK(e[18] == 1 && e[19] == 3);
    CHECK(e[126] == 1);
    check_dtd(e + 54, 1920, 1080); /* preferred: 1080p60 */
    CHECK(e[54] == 0x02 && e[55] == 0x3A); /* 148.5 MHz */
    check_dtd(e + 72, 1280, 720);
    CHECK(e[93] == 0xFD && e[95] <= 23 && e[96] >= 60 && e[99] == 15);
    CHECK(e[111] == 0xFC && memcmp(e + 113, "Ripsaw rework", 13) == 0);

    /* CEA extension: walk the data blocks */
    const uint8_t *x = e + 128;
    CHECK(x[0] == 0x02 && x[1] == 0x03);
    CHECK((x[3] & 0x80) == 0 && (x[3] & 0x30) == 0x30);
    int vdb = 0, adb = 0, vsdb = 0, vcdb = 0, banned = 0, n_vic = 0;
    for (unsigned i = 4; i < x[2];) {
        unsigned tag = x[i] >> 5, len = x[i] & 31;
        const uint8_t *b = x + i + 1;
        CHECK(i + 1 + len <= x[2]);
        if (tag == 2) {
            vdb++;
            for (unsigned k = 0; k < len; k++) {
                unsigned vic = b[k] & 0x7f;
                CHECK(known_vic(vic));
                n_vic++;
            }
            CHECK((b[0] & 0x7f) == 16 && (b[0] & 0x80)); /* 1080p60 first, native */
        } else if (tag == 1) {
            adb++;
            CHECK(len == 3 && (b[0] >> 3) == 1 && (b[0] & 7) == 1); /* LPCM, 2 channels */
        } else if (tag == 3 && len >= 5 && b[0] == 0x03 && b[1] == 0x0C && b[2] == 0x00) {
            vsdb++;
            CHECK(b[3] == 0x10 && b[4] == 0x00);                 /* 1.0.0.0 */
            CHECK(len < 6 || (b[5] & 0x78) == 0);                /* no deep colour */
            CHECK(len < 7 || (b[6] > 0 && b[6] * 5 <= 150));     /* max TMDS <= 150 MHz */
            CHECK(len >= 8 && (b[7] & 0x08) && !(b[7] & 0xC0));  /* game content type, no latency */
        } else if (tag == 3 && len >= 3 && b[0] == 0xD8 && b[1] == 0x5D && b[2] == 0xC4) {
            banned++; /* HDMI Forum block: HDMI 2.x, ALLM, VRR */
        } else if (tag == 7) {
            if (b[0] == 0x00) { vcdb++; CHECK(len == 2 && (b[1] & 0xC0) == 0xC0); }
            if (b[0] == 0x06 || b[0] == 0x0E || b[0] == 0x0F) banned++; /* HDR, 4:2:0 */
        }
        i += 1 + len;
    }
    CHECK(vdb == 1 && adb == 1 && vsdb == 1 && vcdb == 1 && banned == 0);
    CHECK(n_vic == 14);
    CHECK(rs_edid_cea_has_hdmi_vsdb(x) == 1);

    /* batch E: the approved E-SPA write (0x9F) and every packet allowed with the image registered */
    CHECK(rs_edid_spa_location(e) == 0x9F);
    rs_batch b;
    CHECK(rs_build_edid_batch(e, 0x72, &b) == 0);
    rs_allowlist_set_edid(e);
    int refused = 0;
    for (size_t k = 0; k < b.n; k++)
        if (b.step[k].kind == RS_STEP_WRITE && !rs_allowlist_check(0x01, b.step[k].pkt, b.step[k].len, NULL)) refused++;
    rs_allowlist_set_edid(NULL);
    CHECK(refused == 0);

    /* pin */
    CHECK(rs_edid_identify(e, 256) == RS_EDID_REWORK);
    CHECK(rs_edid_verify(e, 256) == 0);
    uint8_t z[256] = {0};
    CHECK(rs_edid_identify(z, 256) == RS_EDID_UNKNOWN);
    e2[200] ^= 1;
    CHECK(rs_edid_verify(e2, 256) != 0);
    CHECK(strcmp(rs_edid_kind_name(RS_EDID_REWORK), "Ripsaw rework") == 0);

    if (rs_edid_identify(e, 256) != RS_EDID_REWORK) {
        fprintf(stderr, "image bytes:");
        for (int k = 0; k < 256; k++) fprintf(stderr, "%s%02x", k % 16 ? " " : "\n  ", e[k]);
        fprintf(stderr, "\n");
    }
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
