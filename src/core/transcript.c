/* Transcript writer and parser (format in transcript.h). */
#include "transcript.h"

#include <stdlib.h>
#include <string.h>

#include "transport.h"

static const char *status_word(int s)
{
    switch (s) {
    case RS_OK: return "OK";
    case RS_ERR_REFUSED: return "REFUSED";
    case RS_ERR_TIMEOUT: return "TIMEOUT";
    case RS_ERR_NO_DEVICE: return "NO_DEVICE";
    case RS_ERR_MISMATCH: return "MISMATCH";
    case RS_ERR_ARG: return "ARG";
    case RS_ERR_STATE: return "STATE";
    default: return "IO";
    }
}

static int status_from_word(const char *w, size_t n)
{
    static const struct { const char *w; int s; } T[] = {
        {"OK", RS_OK}, {"REFUSED", RS_ERR_REFUSED}, {"TIMEOUT", RS_ERR_TIMEOUT},
        {"NO_DEVICE", RS_ERR_NO_DEVICE}, {"MISMATCH", RS_ERR_MISMATCH}, {"ARG", RS_ERR_ARG}, {"STATE", RS_ERR_STATE},
        {"IO", RS_ERR_IO}};
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++)
        if (strlen(T[i].w) == n && strncmp(T[i].w, w, n) == 0) return T[i].s;
    return 1; /* invalid */
}

void rs_tr_write(FILE *f, const rs_tr_entry *e)
{
    if (e->is_in)
        fprintf(f, "IN ep=0x%02x cap=%zu status=%s transferred=%zu data=", e->ep, e->len,
                status_word(e->status), e->transferred);
    else
        fprintf(f, "OUT ep=0x%02x len=%zu data=", e->ep, e->len);
    for (size_t i = 0; i < e->data_len; i++) fprintf(f, "%02x", e->data[i]);
    if (!e->is_in) fprintf(f, " status=%s transferred=%zu", status_word(e->status), e->transferred);
    fputc('\n', f);
    fflush(f);
}

/* Finds "key=" in line and returns a pointer to the value, or NULL. */
static const char *field(const char *line, const char *key)
{
    size_t k = strlen(key);
    for (const char *p = line; (p = strstr(p, key)) != NULL; p += k) {
        if ((p == line || p[-1] == ' ') && p[k] == '=') return p + k + 1;
    }
    return NULL;
}

static int parse_num(const char *v, int base, unsigned long max, unsigned long *out)
{
    if (v == NULL) return -1;
    char *end = NULL;
    unsigned long x = strtoul(v, &end, base);
    if (end == v || (*end != ' ' && *end != '\n' && *end != '\0') || x > max) return -1;
    *out = x;
    return 0;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int rs_tr_parse_line(const char *line, rs_tr_entry *e)
{
    while (*line == ' ' || *line == '\t') line++;
    if (*line == '\0' || *line == '\n' || *line == '#') return 0;
    memset(e, 0, sizeof *e);
    if (strncmp(line, "OUT ", 4) == 0) e->is_in = false;
    else if (strncmp(line, "IN ", 3) == 0) e->is_in = true;
    else return -1;

    unsigned long v;
    if (parse_num(field(line, "ep"), 16, 0xff, &v)) return -1;
    e->ep = (uint8_t)v;
    if (parse_num(field(line, e->is_in ? "cap" : "len"), 10, RS_TR_MAX_DATA, &v)) return -1;
    e->len = v;
    if (parse_num(field(line, "transferred"), 10, RS_TR_MAX_DATA, &v)) return -1;
    e->transferred = v;
    const char *s = field(line, "status");
    if (s == NULL) return -1;
    size_t sn = strcspn(s, " \n");
    e->status = status_from_word(s, sn);
    if (e->status == 1) return -1;

    const char *d = field(line, "data");
    if (d == NULL) return -1;
    size_t n = 0;
    while (hexval(d[0]) >= 0 && hexval(d[1]) >= 0) {
        if (n >= RS_TR_MAX_DATA) return -1;
        e->data[n++] = (uint8_t)(hexval(d[0]) << 4 | hexval(d[1]));
        d += 2;
    }
    if (*d != ' ' && *d != '\n' && *d != '\0') return -1;
    e->data_len = n;
    return 1;
}
