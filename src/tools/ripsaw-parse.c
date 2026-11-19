/* ripsaw-parse: offline parser for raw EP 0x83 captures (no device access).
 *   ripsaw-parse CAPTURE [FRAME_PREFIX]
 * Prints one line per unit and totals. With FRAME_PREFIX, writes each unit's
 * payload to FRAME_PREFIX-NNN.uyvy and all side-block bytes to FRAME_PREFIX.side. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "parser.h"

typedef struct {
    const char *prefix;
    FILE *frame, *side;
    unsigned n;
    size_t side_bytes;
} ctx_t;

static void on_begin(void *c, const rs_unit_header *h)
{
    ctx_t *x = c;
    printf("unit %3u: header id 0x%02x a 0x%02x flags 0x%02x", x->n, h->id, h->a, h->flags);
    if (x->prefix) {
        char name[512];
        snprintf(name, sizeof name, "%s-%03u.uyvy", x->prefix, x->n);
        x->frame = fopen(name, "wb");
    }
}

static void on_data(void *c, const uint8_t *p, size_t n)
{
    ctx_t *x = c;
    if (x->frame) fwrite(p, 1, n, x->frame);
}

static void on_end(void *c, const rs_unit_trailer *t)
{
    ctx_t *x = c;
    if (t->truncated) printf("  -> TRUNCATED after %zu payload bytes\n", t->payload);
    else
        printf("  -> trailer id 0x%02x b 0x%02x cd 0x%02x%02x %s, payload %zu bytes (%.2f lines of 3840)\n", t->id,
               t->b, t->c, t->d, t->ok ? "OK" : "BAD", t->payload, (double)t->payload / 3840.0);
    if (x->frame) { fclose(x->frame); x->frame = NULL; }
    x->n++;
}

static void on_side(void *c, const uint8_t *p, size_t n)
{
    ctx_t *x = c;
    x->side_bytes += n;
    if (x->side) fwrite(p, 1, n, x->side);
}

int main(int argc, char **argv)
{
    if (argc < 2 || argc > 3) { fprintf(stderr, "usage: ripsaw-parse CAPTURE [FRAME_PREFIX]\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    ctx_t x;
    memset(&x, 0, sizeof x);
    if (argc == 3) {
        x.prefix = argv[2];
        char name[512];
        snprintf(name, sizeof name, "%s.side", x.prefix);
        x.side = fopen(name, "wb");
    }
    rs_parser p;
    rs_parser_cb cb = {on_begin, on_data, on_end, on_side, &x};
    rs_parser_init(&p, &cb);
    static uint8_t buf[1 << 16];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) rs_parser_feed(&p, buf, n);
    fclose(f);
    if (x.frame) { fclose(x.frame); printf("  -> (capture ended inside this unit)\n"); }
    if (x.side) fclose(x.side);
    const rs_parser_stats *s = &p.st;
    printf("totals: %llu bytes in, units begun %llu, ok %llu, bad trailer %llu, truncated %llu, bad header %llu, "
           "side blocks %llu (%zu bytes), side too long %llu, stray markers %llu, discarded %llu\n",
           (unsigned long long)s->bytes_in, (unsigned long long)s->units_begun, (unsigned long long)s->units_ok,
           (unsigned long long)s->units_bad_trailer, (unsigned long long)s->units_truncated,
           (unsigned long long)s->bad_header_checksum, (unsigned long long)s->side_blocks, x.side_bytes,
           (unsigned long long)s->side_too_long, (unsigned long long)s->stray_markers,
           (unsigned long long)s->bytes_discarded);
    return 0;
}
