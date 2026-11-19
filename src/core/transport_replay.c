/* Replay transport: serves a recorded transcript, checking every OUT packet. */
#include <stdlib.h>
#include <string.h>

#include "transcript.h"
#include "transport.h"

const char *rs_status_name(int s)
{
    switch (s) {
    case RS_OK: return "OK";
    case RS_ERR_REFUSED: return "REFUSED (not on allowlist)";
    case RS_ERR_IO: return "I/O error";
    case RS_ERR_TIMEOUT: return "timeout";
    case RS_ERR_NO_DEVICE: return "no device";
    case RS_ERR_MISMATCH: return "replay mismatch";
    case RS_ERR_ARG: return "bad argument";
    case RS_ERR_STATE: return "unexpected device state (nothing changed by the guard)";
    default: return "unknown";
    }
}

typedef struct {
    rs_transport base;
    rs_tr_entry *entries;
    size_t count, next;
} rs_replay;

static int replay_out(rs_transport *t, uint8_t ep, const uint8_t *data, size_t len,
                      size_t *transferred, unsigned timeout_ms)
{
    (void)timeout_ms;
    rs_replay *r = (rs_replay *)t;
    if (r->next >= r->count) return RS_ERR_MISMATCH;
    const rs_tr_entry *e = &r->entries[r->next];
    if (e->is_in || e->ep != ep || e->len != len || e->data_len != len ||
        memcmp(e->data, data, len) != 0)
        return RS_ERR_MISMATCH;
    r->next++;
    if (transferred) *transferred = e->transferred;
    return e->status;
}

static int replay_in(rs_transport *t, uint8_t ep, uint8_t *buf, size_t cap, size_t *transferred,
                     unsigned timeout_ms)
{
    (void)timeout_ms;
    rs_replay *r = (rs_replay *)t;
    if (r->next >= r->count) return RS_ERR_MISMATCH;
    const rs_tr_entry *e = &r->entries[r->next];
    if (!e->is_in || e->ep != ep || e->data_len > cap) return RS_ERR_MISMATCH;
    r->next++;
    memcpy(buf, e->data, e->data_len);
    if (transferred) *transferred = e->data_len;
    return e->status;
}

static void replay_close(rs_transport *t)
{
    rs_replay *r = (rs_replay *)t;
    free(r->entries);
    free(r);
}

rs_transport *rs_replay_open_mem(const char *text)
{
    if (text == NULL) return NULL;
    rs_replay *r = calloc(1, sizeof *r);
    if (r == NULL) return NULL;
    r->base.bulk_out = replay_out;
    r->base.bulk_in = replay_in;
    r->base.close = replay_close;
    size_t capn = 0;
    const char *p = text;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        char line[4 * RS_TR_MAX_DATA];
        if (n >= sizeof line) goto fail;
        memcpy(line, p, n);
        line[n] = '\0';
        rs_tr_entry e;
        int k = rs_tr_parse_line(line, &e);
        if (k < 0) goto fail;
        if (k == 1) {
            if (r->count == capn) {
                capn = capn ? capn * 2 : 16;
                rs_tr_entry *ne = realloc(r->entries, capn * sizeof *ne);
                if (ne == NULL) goto fail;
                r->entries = ne;
            }
            r->entries[r->count++] = e;
        }
        p += n + (nl ? 1 : 0);
    }
    return &r->base;
fail:
    free(r->entries);
    free(r);
    return NULL;
}
