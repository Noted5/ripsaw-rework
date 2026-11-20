/* Fuzz target for everything that parses data coming from the device or the monitor:
 * the stream parser and frame assembler (EP 0x83 bytes), the latency-clock decoder (frame
 * pixels) and the CEA/EDID HDMI-block check (monitor EDID via the ADV7511).
 *
 * libFuzzer form: LLVMFuzzerTestOneInput. Apple clang ships no libFuzzer runtime, so with
 * -DRS_STANDALONE_FUZZ this file also has a small mutation driver (no coverage feedback):
 *   fuzz_stream SECONDS [SEED_FILE...]
 * Build with -fsanitize=address,undefined; any memory error or UB aborts the run. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "capture.h"
#include "latency.h"
#include "parser.h"
#include "tx.h"

static uint64_t g_cb_bytes;
static void cb_begin(void *c, const rs_unit_header *h) { (void)c; g_cb_bytes += h->id; }
static void cb_data(void *c, const uint8_t *p, size_t n) { (void)c; if (n) g_cb_bytes += p[0] + p[n - 1]; }
static void cb_end(void *c, const rs_unit_trailer *t) { (void)c; g_cb_bytes += t->ok; }
static void cb_side(void *c, const uint8_t *p, size_t n) { (void)c; if (n) g_cb_bytes += p[n / 2]; }

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size == 0) return 0;
    /* 1. parser, fed in chunks whose sizes come from the data itself */
    rs_parser p;
    rs_parser_cb cb = {cb_begin, cb_data, cb_end, cb_side, NULL};
    rs_parser_init(&p, &cb);
    size_t off = 0, k = 0;
    while (off < size) {
        size_t chunk = 1 + (size_t)(data[k++ % size] * 37u) % 4096u;
        if (chunk > size - off) chunk = size - off;
        rs_parser_feed(&p, data + off, chunk);
        off += chunk;
    }
    /* 2. assembler with a small frame size so complete frames are reachable */
    static rs_ring *ring;
    if (!ring) ring = rs_ring_create(3, 7680);
    rs_assembler a;
    rs_asm_init(&a, ring, 7680, NULL);
    a.side_cb = cb_side;
    rs_asm_feed(&a, data, size);
    static uint8_t out[7680];
    rs_frame_info fi;
    while (rs_ring_pop(ring, out, sizeof out, &fi, 0)) g_cb_bytes += fi.len;
    /* 3. EDID CEA block check on the first 128 bytes */
    uint8_t cea[128] = {0};
    memcpy(cea, data, size < 128 ? size : 128);
    g_cb_bytes += (uint64_t)rs_edid_cea_has_hdmi_vsdb(cea);
    /* 4. latency decoder: treat the data as a tiny UYVY frame */
    unsigned w = 80 + (unsigned)(data[0] % 64u) * 2u, h = 20 + (unsigned)(data[size - 1] % 40u);
    size_t need = (size_t)w * h * 2u;
    if (size >= need) {
        uint32_t code;
        g_cb_bytes += (uint64_t)rs_latency_decode(data, w, h, &code);
    }
    return 0;
}

#ifdef RS_STANDALONE_FUZZ
static uint64_t rng_state = 0x9E3779B97F4A7C15ull;
static uint64_t rnd(void)
{
    rng_state ^= rng_state << 13; rng_state ^= rng_state >> 7; rng_state ^= rng_state << 17;
    return rng_state;
}

#define MAXLEN (256 * 1024)
static const uint8_t MARKERS[][4] = {{0x00, 0xFF, 0xFF, 0xC0}, {0x00, 0xFF, 0xFF, 0xC1}, {0x00, 0xFF, 0xFF, 0x58}};

static size_t mutate(uint8_t *b, size_t n)
{
    int ops = 1 + (int)(rnd() % 8);
    for (int i = 0; i < ops; i++) {
        size_t pos = n ? (size_t)(rnd() % n) : 0;
        switch (rnd() % 9) {
        case 0: if (n) b[pos] ^= (uint8_t)(1u << (rnd() % 8)); break;            /* bit flip */
        case 1: if (n) b[pos] = (uint8_t)rnd(); break;                            /* random byte */
        case 2: { static const uint8_t iv[] = {0x00, 0xFF, 0xC0, 0xC1, 0x58, 0x7F, 0x80, 0xAA, 0x55};
                  if (n) b[pos] = iv[rnd() % sizeof iv]; } break;                  /* interesting byte */
        case 3: if (n + 4 <= MAXLEN) { memmove(b + pos + 4, b + pos, n - pos); memcpy(b + pos, MARKERS[rnd() % 3], 4); n += 4; } break;
        case 4: if (pos + 8 <= n) { b[pos + 4] = (uint8_t)rnd(); b[pos + 5] = (uint8_t)rnd(); b[pos + 6] = 0xFF; b[pos + 7] = 0xFF; } break; /* wild lengths */
        case 5: n = pos; break;                                                   /* truncate */
        case 6: if (n && n * 2 <= MAXLEN) { size_t l = (size_t)(rnd() % n); memcpy(b + n, b + (size_t)(rnd() % (n - l + 1)), l); n += l; } break; /* splice */
        case 7: if (n > 1) { size_t l = (size_t)(rnd() % (n - pos)); memmove(b + pos, b + pos + l, n - pos - l); n -= l; } break; /* delete */
        case 8: if (n + 16 <= MAXLEN) { for (int q = 0; q < 16; q++) b[n++] = (uint8_t)rnd(); } break; /* append */
        }
    }
    return n;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: fuzz_stream SECONDS [SEED_FILE...]\n"); return 2; }
    long secs = strtol(argv[1], NULL, 10);
    static uint8_t seeds[8][MAXLEN];
    size_t seedlen[8] = {0};
    int ns = 0;
    for (int i = 2; i < argc && ns < 8; i++) {
        FILE *f = fopen(argv[i], "rb");
        if (!f) continue;
        seedlen[ns] = fread(seeds[ns], 1, MAXLEN, f);
        fclose(f);
        if (seedlen[ns]) ns++;
    }
    if (ns == 0) { for (size_t i = 0; i < 4096; i++) seeds[0][i] = (uint8_t)rnd(); seedlen[0] = 4096; ns = 1; }
    rng_state ^= (uint64_t)time(NULL);
    static uint8_t buf[MAXLEN];
    uint64_t iters = 0;
    time_t end = time(NULL) + secs, next = time(NULL) + 60;
    while (time(NULL) < end) {
        int s = (int)(rnd() % (uint64_t)ns);
        size_t n = seedlen[s];
        size_t start = 0;
        if (n > 65536 && rnd() % 2) { start = (size_t)(rnd() % (n - 65536)); n = 65536; } /* window of a long seed */
        memcpy(buf, seeds[s] + start, n);
        n = mutate(buf, n);
        LLVMFuzzerTestOneInput(buf, n);
        iters++;
        if (time(NULL) >= next) { printf("%llu iterations\n", (unsigned long long)iters); fflush(stdout); next += 60; }
    }
    printf("done: %llu iterations in %ld s, no crash (checksum %llu)\n", (unsigned long long)iters, secs,
           (unsigned long long)g_cb_bytes);
    return 0;
}
#endif
