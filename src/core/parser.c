/* Streaming parser for the Ripsaw stream (docs/protocol-spec.md §7).
 *
 * Markers are 00 FF FF cc with cc = C0 (unit start, 4-byte header),
 * C1 (unit end, 5-byte trailer) or 58 (side block: 4-byte big-endian length,
 * then that many bytes in which markers are not recognised). Everything else
 * between a header and a trailer is payload. Markers, headers and lengths may
 * be split across feed() calls. */
#include "parser.h"

#include <string.h>

enum { S_HUNT, S_HDR, S_PAYLOAD, S_TRL, S_AFTER, S_SIDE_LEN, S_SIDE };

void rs_parser_init(rs_parser *p, const rs_parser_cb *cb)
{
    memset(p, 0, sizeof *p);
    if (cb) p->cb = *cb;
    p->state = S_HUNT;
}

static void emit_payload(rs_parser *p, const uint8_t *d, size_t n)
{
    if (n == 0) return;
    p->payload += n;
    if (p->cb.frame_data) p->cb.frame_data(p->cb.ctx, d, n);
}

/* Bytes held as a possible marker turned out not to be one. */
static void flush_hold(rs_parser *p)
{
    if (p->held == 0) return;
    if (p->state == S_PAYLOAD) emit_payload(p, p->hold, (size_t)p->held);
    else p->st.bytes_discarded += (uint64_t)p->held;
    p->held = 0;
}

static void end_unit(rs_parser *p, const uint8_t *t, bool truncated)
{
    rs_unit_trailer tr;
    memset(&tr, 0, sizeof tr);
    tr.truncated = truncated;
    tr.payload = p->payload;
    if (t) {
        tr.id = t[0];
        tr.b = t[1];
        tr.c = t[2];
        tr.d = t[3];
        tr.ok = (uint8_t)(t[0] + t[1] + t[2] + t[3] + 0xC1) == t[4] && t[0] == p->hdr.id;
    }
    if (truncated) p->st.units_truncated++;
    else if (tr.ok) p->st.units_ok++;
    else p->st.units_bad_trailer++;
    if (p->cb.frame_end) p->cb.frame_end(p->cb.ctx, &tr);
}

static void on_marker(rs_parser *p, uint8_t c)
{
    switch (p->state) {
    case S_PAYLOAD:
        if (c == 0xC1) { p->state = S_TRL; p->got = 0; }
        else if (c == 0xC0) { end_unit(p, NULL, true); p->state = S_HDR; p->got = 0; }
        else p->st.stray_markers++; /* a side marker inside a unit: corrupt, dropped */
        break;
    case S_AFTER:
        if (c == 0x58) { p->state = S_SIDE_LEN; p->got = 0; }
        else if (c == 0xC0) { p->state = S_HDR; p->got = 0; }
        else { p->st.stray_markers++; p->state = S_HUNT; }
        break;
    default: /* S_HUNT */
        if (c == 0xC0) { p->state = S_HDR; p->got = 0; }
        else p->st.stray_markers++;
        break;
    }
}

/* Handles one complete fixed-size field (header, trailer or side length). */
static void field_done(rs_parser *p)
{
    const uint8_t *b = p->buf;
    if (p->state == S_HDR) {
        if ((uint8_t)(b[0] + b[1] + b[2] + 0xC0) != b[3]) {
            p->st.bad_header_checksum++;
            p->state = S_HUNT;
            return;
        }
        p->hdr.id = b[0];
        p->hdr.a = b[1];
        p->hdr.flags = b[2];
        p->payload = 0;
        p->st.units_begun++;
        if (p->cb.frame_begin) p->cb.frame_begin(p->cb.ctx, &p->hdr);
        p->state = S_PAYLOAD;
    } else if (p->state == S_TRL) {
        end_unit(p, b, false);
        p->state = S_AFTER;
    } else { /* S_SIDE_LEN */
        uint32_t len = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
        if (len > RS_SIDE_MAX) {
            p->st.side_too_long++;
            p->state = S_HUNT;
            return;
        }
        p->st.side_blocks++;
        p->side_left = len;
        p->state = len ? S_SIDE : S_HUNT;
    }
}

void rs_parser_feed(rs_parser *p, const uint8_t *d, size_t len)
{
    if (p == NULL || d == NULL) return;
    p->st.bytes_in += len;
    size_t i = 0;
    while (i < len) {
        int s = p->state;
        if (s == S_HDR || s == S_TRL || s == S_SIDE_LEN) {
            int need = s == S_TRL ? 5 : 4;
            while (i < len && p->got < need) p->buf[p->got++] = d[i++];
            if (p->got == need) field_done(p);
            continue;
        }
        if (s == S_SIDE) {
            size_t n = len - i < p->side_left ? len - i : p->side_left;
            if (p->cb.side_data) p->cb.side_data(p->cb.ctx, d + i, n);
            p->side_left -= (uint32_t)n;
            i += n;
            if (p->side_left == 0) p->state = S_HUNT;
            continue;
        }
        /* S_HUNT, S_PAYLOAD, S_AFTER: look for markers. */
        if (p->held == 0) {
            const uint8_t *z = memchr(d + i, 0x00, len - i);
            size_t run = z ? (size_t)(z - (d + i)) : len - i;
            if (run) {
                if (s == S_PAYLOAD) emit_payload(p, d + i, run);
                else p->st.bytes_discarded += run;
                i += run;
                continue;
            }
            p->hold[p->held++] = d[i++]; /* 0x00 */
            continue;
        }
        uint8_t b = d[i];
        if (p->held < 3) {
            if (b == 0xFF) { p->hold[p->held++] = b; i++; }
            else flush_hold(p); /* b is reprocessed */
            continue;
        }
        /* held == 3: 00 FF FF seen */
        if (b == 0xC0 || b == 0xC1 || b == 0x58) {
            p->held = 0;
            i++;
            on_marker(p, b);
        } else {
            flush_hold(p);
        }
    }
}
