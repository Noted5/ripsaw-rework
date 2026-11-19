/* Streaming parser for the Ripsaw EP 0x83 data (docs/protocol-spec.md §7).
 * The stream is untrusted input: any byte sequence must be handled without
 * crashing; malformed parts are counted and skipped. */
#ifndef RS_PARSER_H
#define RS_PARSER_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t id, a, flags; /* C0 header bytes (checksum already verified) */
} rs_unit_header;

typedef struct {
    uint8_t id, b, c, d; /* C1 trailer bytes */
    bool ok;             /* trailer checksum correct and id equals the header id */
    bool truncated;      /* unit ended by a new C0 instead of a C1 trailer */
    size_t payload;      /* payload bytes delivered for this unit */
} rs_unit_trailer;

typedef struct {
    void (*frame_begin)(void *ctx, const rs_unit_header *h);
    void (*frame_data)(void *ctx, const uint8_t *p, size_t n);
    void (*frame_end)(void *ctx, const rs_unit_trailer *t);
    void (*side_data)(void *ctx, const uint8_t *p, size_t n);
    void *ctx;
} rs_parser_cb;

typedef struct {
    uint64_t units_begun, units_ok, units_bad_trailer, units_truncated;
    uint64_t bad_header_checksum, side_blocks, side_too_long, stray_markers;
    uint64_t bytes_in, bytes_discarded;
} rs_parser_stats;

#define RS_SIDE_MAX 65536u /* larger side blocks are treated as corrupt */

typedef struct {
    int state;
    uint8_t hold[4];  /* pending bytes that may start a marker */
    int held;
    uint8_t buf[8];   /* header / trailer / length being collected */
    int got;
    rs_unit_header hdr;
    size_t payload;
    uint32_t side_left;
    rs_parser_cb cb;
    rs_parser_stats st;
} rs_parser;

void rs_parser_init(rs_parser *p, const rs_parser_cb *cb);
void rs_parser_feed(rs_parser *p, const uint8_t *data, size_t len);

#endif
