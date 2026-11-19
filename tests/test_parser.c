/* Tests for the stream parser (spec §7), on synthetic streams. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "parser.h"

static int failures = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

typedef struct {
    int begins, ends, ends_ok, ends_trunc;
    rs_unit_header last_hdr;
    rs_unit_trailer last_trl;
    uint8_t payload[8192];
    size_t payload_n;
    uint8_t side[8192];
    size_t side_n;
} rec;

static void on_begin(void *c, const rs_unit_header *h) { rec *r = c; r->begins++; r->last_hdr = *h; }
static void on_data(void *c, const uint8_t *p, size_t n)
{
    rec *r = c;
    if (r->payload_n + n <= sizeof r->payload) memcpy(r->payload + r->payload_n, p, n);
    r->payload_n += n;
}
static void on_end(void *c, const rs_unit_trailer *t)
{
    rec *r = c;
    r->ends++;
    r->ends_ok += t->ok;
    r->ends_trunc += t->truncated;
    r->last_trl = *t;
}
static void on_side(void *c, const uint8_t *p, size_t n)
{
    rec *r = c;
    if (r->side_n + n <= sizeof r->side) memcpy(r->side + r->side_n, p, n);
    r->side_n += n;
}

/* Builds: C0 header, payload, C1 trailer, optional 58 side block. */
static size_t build_unit(uint8_t *o, uint8_t id, const uint8_t *pay, size_t pn, const uint8_t *side, size_t sn)
{
    size_t k = 0;
    const uint8_t a = 0x01, fl = 0x81;
    o[k++] = 0x00; o[k++] = 0xff; o[k++] = 0xff; o[k++] = 0xc0;
    o[k++] = id; o[k++] = a; o[k++] = fl; o[k++] = (uint8_t)(id + a + fl + 0xc0);
    memcpy(o + k, pay, pn); k += pn;
    const uint8_t b = 0x02, c = 0x04, d = 0x38;
    o[k++] = 0x00; o[k++] = 0xff; o[k++] = 0xff; o[k++] = 0xc1;
    o[k++] = id; o[k++] = b; o[k++] = c; o[k++] = d; o[k++] = (uint8_t)(id + b + c + d + 0xc1);
    if (side) {
        o[k++] = 0x00; o[k++] = 0xff; o[k++] = 0xff; o[k++] = 0x58;
        o[k++] = (uint8_t)(sn >> 24); o[k++] = (uint8_t)(sn >> 16); o[k++] = (uint8_t)(sn >> 8); o[k++] = (uint8_t)sn;
        memcpy(o + k, side, sn); k += sn;
    }
    return k;
}

static void make_payload(uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) p[i] = (uint8_t)(0x10 + (i * 7) % 0xe0); /* never 0x00 or 0xff */
}

static rs_parser_cb cbs(rec *r) { rs_parser_cb c = {on_begin, on_data, on_end, on_side, r}; return c; }

static void test_one_unit_with_side_block(void)
{
    uint8_t pay[1000], side[64], s[2000];
    make_payload(pay, sizeof pay);
    for (size_t i = 0; i < sizeof side; i++) side[i] = (uint8_t)i;
    size_t n = build_unit(s, 7, pay, sizeof pay, side, sizeof side);
    static rec r; memset(&r, 0, sizeof r);
    rs_parser p; rs_parser_cb c = cbs(&r);
    rs_parser_init(&p, &c);
    rs_parser_feed(&p, s, n);
    CHECK(r.begins == 1 && r.last_hdr.id == 7 && r.last_hdr.flags == 0x81);
    CHECK(r.ends == 1 && r.ends_ok == 1 && r.last_trl.payload == sizeof pay);
    CHECK(r.last_trl.c == 0x04 && r.last_trl.d == 0x38);
    CHECK(r.payload_n == sizeof pay && memcmp(r.payload, pay, sizeof pay) == 0);
    CHECK(r.side_n == sizeof side && memcmp(r.side, side, sizeof side) == 0);
    CHECK(p.st.units_ok == 1 && p.st.side_blocks == 1);
}

static void test_byte_by_byte_feed_gives_same_result(void)
{
    uint8_t pay[777], side[33], s[4000];
    make_payload(pay, sizeof pay);
    memset(side, 0x5a, sizeof side);
    size_t n = build_unit(s, 1, pay, sizeof pay, side, sizeof side);
    n += build_unit(s + n, 2, pay, sizeof pay, NULL, 0);
    static rec r; memset(&r, 0, sizeof r);
    rs_parser p; rs_parser_cb c = cbs(&r);
    rs_parser_init(&p, &c);
    for (size_t i = 0; i < n; i++) rs_parser_feed(&p, s + i, 1);
    CHECK(r.begins == 2 && r.ends == 2 && r.ends_ok == 2);
    CHECK(r.payload_n == 2 * sizeof pay && memcmp(r.payload, pay, sizeof pay) == 0 &&
          memcmp(r.payload + sizeof pay, pay, sizeof pay) == 0);
    CHECK(r.side_n == sizeof side);
}

static void test_bad_header_checksum_is_skipped(void)
{
    uint8_t pay[100], s[400];
    make_payload(pay, sizeof pay);
    size_t n = build_unit(s, 3, pay, sizeof pay, NULL, 0);
    s[7] ^= 0x01; /* header checksum */
    static rec r; memset(&r, 0, sizeof r);
    rs_parser p; rs_parser_cb c = cbs(&r);
    rs_parser_init(&p, &c);
    rs_parser_feed(&p, s, n);
    CHECK(r.begins == 0 && r.ends == 0 && r.payload_n == 0);
    CHECK(p.st.bad_header_checksum == 1);
}

static void test_trailer_id_mismatch_is_reported(void)
{
    uint8_t pay[100], s[400];
    make_payload(pay, sizeof pay);
    size_t n = build_unit(s, 3, pay, sizeof pay, NULL, 0);
    s[8 + sizeof pay + 4] = 4;                        /* trailer id */
    s[8 + sizeof pay + 8] = (uint8_t)(4 + 2 + 4 + 0x38 + 0xc1); /* keep its checksum valid */
    static rec r; memset(&r, 0, sizeof r);
    rs_parser p; rs_parser_cb c = cbs(&r);
    rs_parser_init(&p, &c);
    rs_parser_feed(&p, s, n);
    CHECK(r.begins == 1 && r.ends == 1 && r.ends_ok == 0);
    CHECK(p.st.units_bad_trailer == 1);
}

static void test_markers_inside_side_block_are_data(void)
{
    uint8_t pay[50], side[16] = {0x00, 0xff, 0xff, 0xc0, 1, 2, 3, 4, 0x00, 0xff, 0xff, 0xc1, 9, 9, 9, 9};
    uint8_t s[400];
    make_payload(pay, sizeof pay);
    size_t n = build_unit(s, 5, pay, sizeof pay, side, sizeof side);
    n += build_unit(s + n, 6, pay, sizeof pay, NULL, 0);
    static rec r; memset(&r, 0, sizeof r);
    rs_parser p; rs_parser_cb c = cbs(&r);
    rs_parser_init(&p, &c);
    rs_parser_feed(&p, s, n);
    CHECK(r.side_n == sizeof side && memcmp(r.side, side, sizeof side) == 0);
    CHECK(r.begins == 2 && r.ends_ok == 2);
}

static void test_new_header_inside_unit_truncates_it(void)
{
    uint8_t pay[60], s[400];
    make_payload(pay, sizeof pay);
    size_t k = build_unit(s, 1, pay, sizeof pay, NULL, 0);
    k = 8 + 20;                     /* cut unit 1 after 20 payload bytes */
    k += build_unit(s + k, 2, pay, sizeof pay, NULL, 0);
    static rec r; memset(&r, 0, sizeof r);
    rs_parser p; rs_parser_cb c = cbs(&r);
    rs_parser_init(&p, &c);
    rs_parser_feed(&p, s, k);
    CHECK(r.begins == 2 && r.ends == 2 && r.ends_trunc == 1 && r.ends_ok == 1);
    CHECK(p.st.units_truncated == 1);
}

static void test_partial_marker_bytes_in_payload_pass_through(void)
{
    uint8_t pay[] = {0x20, 0x00, 0xff, 0x30, 0x00, 0x40, 0x00, 0xff, 0xff, 0x41};
    uint8_t s[200];
    size_t n = build_unit(s, 9, pay, sizeof pay, NULL, 0);
    static rec r; memset(&r, 0, sizeof r);
    rs_parser p; rs_parser_cb c = cbs(&r);
    rs_parser_init(&p, &c);
    rs_parser_feed(&p, s, n);
    CHECK(r.ends_ok == 1 && r.payload_n == sizeof pay && memcmp(r.payload, pay, sizeof pay) == 0);
}

static void test_oversized_side_block_is_rejected_and_parser_recovers(void)
{
    uint8_t pay[40], s[400];
    make_payload(pay, sizeof pay);
    size_t n = build_unit(s, 1, pay, sizeof pay, NULL, 0);
    const uint8_t bad[] = {0x00, 0xff, 0xff, 0x58, 0x7f, 0xff, 0xff, 0xff};
    memcpy(s + n, bad, sizeof bad); n += sizeof bad;
    n += build_unit(s + n, 2, pay, sizeof pay, NULL, 0);
    static rec r; memset(&r, 0, sizeof r);
    rs_parser p; rs_parser_cb c = cbs(&r);
    rs_parser_init(&p, &c);
    rs_parser_feed(&p, s, n);
    CHECK(p.st.side_too_long == 1 && r.begins == 2 && r.ends_ok == 2);
}

static void test_garbage_before_first_header_is_discarded(void)
{
    uint8_t pay[40], s[400];
    make_payload(pay, sizeof pay);
    for (int i = 0; i < 100; i++) s[i] = (uint8_t)(i * 37);
    size_t n = 100 + build_unit(s + 100, 1, pay, sizeof pay, NULL, 0);
    static rec r; memset(&r, 0, sizeof r);
    rs_parser p; rs_parser_cb c = cbs(&r);
    rs_parser_init(&p, &c);
    rs_parser_feed(&p, s, n);
    CHECK(r.begins == 1 && r.ends_ok == 1 && r.payload_n == sizeof pay);
    CHECK(p.st.bytes_in == n);
}

int main(void)
{
    test_one_unit_with_side_block();
    test_byte_by_byte_feed_gives_same_result();
    test_bad_header_checksum_is_skipped();
    test_trailer_id_mismatch_is_reported();
    test_markers_inside_side_block_are_data();
    test_new_header_inside_unit_truncates_it();
    test_partial_marker_bytes_in_payload_pass_through();
    test_oversized_side_block_is_rejected_and_parser_recovers();
    test_garbage_before_first_header_is_discarded();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
