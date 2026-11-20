/* Generated status screens (see screens.h). Own design: dark background, a rounded panel with
 * a coloured accent bar and a round icon, a large title and a few lines of help text, drawn with
 * an own 5x7 pixel font. */
#include "screens.h"

#include <string.h>

/* 5x7 glyphs, one byte per row, low 5 bits, 0x10 = leftmost pixel. Lower case prints as upper
 * case, except 'x' (used in "1920x1080"). */
static const struct {
    char c;
    uint8_t r[7];
} FONT[] = {
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}}, {'!', {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04}},
    {'\'', {0x04, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00}}, {'(', {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02}},
    {')', {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08}}, {'+', {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00}},
    {',', {0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08}}, {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
    {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}}, {'/', {0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10}},
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}}, {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}}, {'3', {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}},
    {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}}, {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
    {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}}, {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}}, {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
    {':', {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00}}, {'?', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04}},
    {'A', {0x0E, 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11}}, {'B', {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}},
    {'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}}, {'D', {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}},
    {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}}, {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
    {'G', {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}}, {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'I', {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}}, {'J', {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}},
    {'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}}, {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}},
    {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}}, {'N', {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}},
    {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}}, {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
    {'Q', {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}}, {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
    {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}}, {'T', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
    {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}}, {'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}},
    {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}}, {'X', {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}},
    {'Y', {0x11, 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04}}, {'Z', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}},
    {'x', {0x00, 0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11}},
};

static const uint8_t *glyph(char c)
{
    if (c >= 'a' && c <= 'z' && c != 'x') c = (char)(c - 'a' + 'A');
    for (size_t i = 0; i < sizeof FONT / sizeof FONT[0]; i++)
        if (FONT[i].c == c) return FONT[i].r;
    return FONT[0].r; /* unknown: blank */
}

typedef struct {
    uint8_t y, u, v;
} yuv;

/* RGB -> BT.709 full-range YCbCr (the card's encoding; the plugin's default). */
static yuv rgb(int r, int g, int b)
{
    double y = 0.2126 * r + 0.7152 * g + 0.0722 * b;
    double u = (b - y) / 1.8556 + 128.0, v = (r - y) / 1.5748 + 128.0;
    yuv o = {(uint8_t)(y + 0.5), (uint8_t)(u < 0 ? 0 : u > 255 ? 255 : u + 0.5), (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5)};
    return o;
}

typedef struct {
    uint8_t *f;
    unsigned w, h;
} canvas;

/* UYVY: chroma is shared by a pixel pair; the pixel's own colour wins for its pair (fine at the
 * sizes drawn here). */
static void px(canvas *c, unsigned x, unsigned y, yuv col)
{
    if (x >= c->w || y >= c->h) return;
    uint8_t *p = c->f + ((size_t)y * c->w + (x & ~1u)) * 2;
    p[0] = col.u;
    p[2] = col.v;
    p[(x & 1u) ? 3 : 1] = col.y;
}

static void rect(canvas *c, unsigned x0, unsigned y0, unsigned w, unsigned h, unsigned radius, yuv col)
{
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++) {
            if (radius) { /* rounded corners */
                unsigned dx = x < radius ? radius - x : (x >= w - radius ? x - (w - radius) + 1 : 0);
                unsigned dy = y < radius ? radius - y : (y >= h - radius ? y - (h - radius) + 1 : 0);
                if (dx && dy && dx * dx + dy * dy > radius * radius) continue;
            }
            px(c, x0 + x, y0 + y, col);
        }
}

static void disc(canvas *c, unsigned cx, unsigned cy, unsigned r, yuv col)
{
    for (unsigned y = 0; y <= 2 * r; y++)
        for (unsigned x = 0; x <= 2 * r; x++) {
            int dx = (int)x - (int)r, dy = (int)y - (int)r;
            if (dx * dx + dy * dy <= (int)(r * r)) px(c, cx - r + x, cy - r + y, col);
        }
}

static unsigned text_width(const char *s, unsigned scale) { return s ? (unsigned)strlen(s) * 6u * scale : 0; }

static void text(canvas *c, unsigned x0, unsigned y0, const char *s, unsigned scale, yuv col)
{
    for (size_t k = 0; s && s[k]; k++) {
        const uint8_t *g = glyph(s[k]);
        for (unsigned r = 0; r < 7; r++)
            for (unsigned b = 0; b < 5; b++) {
                if (!(g[r] & (0x10 >> b))) continue;
                for (unsigned dy = 0; dy < scale; dy++)
                    for (unsigned dx = 0; dx < scale; dx++)
                        px(c, x0 + (unsigned)k * 6 * scale + b * scale + dx, y0 + r * scale + dy, col);
            }
    }
}

typedef struct {
    const char *title;
    char icon;
    int r, g, b; /* accent colour */
    const char *body[3];
} screen_def;

static const screen_def SCREENS[RS_SCREEN_COUNT] = {
    [RS_SCREEN_NO_SIGNAL] = {"NO SIGNAL", '!', 255, 176, 32,
                             {"Check that the HDMI cable is plugged in", "and that the source device is switched on.", NULL}},
    [RS_SCREEN_OUT_OF_RANGE] = {"SIGNAL OUT OF RANGE", '!', 255, 176, 32,
                                {"Set the source to 1080p or 720p", "at 60, 50, 30, 25 or 24 fps.", NULL}},
    [RS_SCREEN_CONNECTING] = {"CONNECTING...", 'I', 70, 140, 255, {"Starting the capture card.", NULL, NULL}},
    [RS_SCREEN_PROTECTED] = {"PROTECTED CONTENT", 'X', 230, 60, 60,
                             {"The source sends HDCP-protected video,", "which cannot be captured or recorded.",
                              "Turn off HDCP on the source if possible."}},
    [RS_SCREEN_NO_DEVICE] = {"CARD NOT FOUND", '?', 140, 160, 190,
                             {"Connect the Ripsaw to a USB 3 port.", "Retrying every few seconds.", NULL}},
};

const char *rs_screen_title(rs_screen kind)
{
    return (unsigned)kind < RS_SCREEN_COUNT ? SCREENS[kind].title : "?";
}

void rs_make_screen(uint8_t *uyvy, unsigned width, unsigned height, rs_screen kind, const char *detail)
{
    if (!uyvy || width < 64 || height < 48 || (width & 1u)) {
        if (uyvy && width >= 2 && height >= 1)
            for (size_t i = 0; i < (size_t)width * height; i++) { uyvy[2 * i] = 128; uyvy[2 * i + 1] = 16; }
        return;
    }
    if ((unsigned)kind >= RS_SCREEN_COUNT) kind = RS_SCREEN_NO_SIGNAL;
    const screen_def *d = &SCREENS[kind];
    canvas c = {uyvy, width, height};

    /* background: near black with a soft vertical gradient */
    for (unsigned y = 0; y < height; y++) {
        yuv col = rgb(10 + (int)(12u * y / height), 11 + (int)(12u * y / height), 14 + (int)(14u * y / height));
        for (unsigned x = 0; x < width; x += 2) {
            uint8_t *p = uyvy + ((size_t)y * width + x) * 2;
            p[0] = col.u, p[1] = col.y, p[2] = col.v, p[3] = col.y;
        }
    }

    yuv accent = rgb(d->r, d->g, d->b), panel = rgb(38, 40, 46), white = rgb(240, 240, 240), grey = rgb(185, 188, 194),
        dark = rgb(20, 20, 24);
    unsigned title_s = height / 90 ? height / 90 : 1; /* 12 at 1080 lines */
    unsigned pw = width * 84 / 100, icon_r = title_s * 6, pad = title_s * 4;
    unsigned tx_rel = pad + 2 * icon_r + pad;  /* text column, relative to the panel */
    unsigned avail = pw > tx_rel + pad ? pw - tx_rel - pad : pw / 2;

    /* fit the title and the body lines into the text column */
    while (title_s > 1 && text_width(d->title, title_s) > avail) title_s--;
    unsigned body_s = height / 216 ? height / 216 : 1; /* 5 at 1080 lines */
    size_t longest = detail ? strlen(detail) : 0;
    for (int i = 0; i < 3; i++)
        if (d->body[i] && strlen(d->body[i]) > longest) longest = strlen(d->body[i]);
    while (body_s > 1 && longest * 6u * body_s > avail) body_s--;

    unsigned lines = (detail ? 1u : 0u);
    for (int i = 0; i < 3; i++) lines += d->body[i] ? 1u : 0u;
    unsigned line_h = body_s * 11;
    unsigned ph = pad + title_s * 7 + title_s * 4 + lines * line_h + pad;
    if (ph < 2 * icon_r + 2 * pad) ph = 2 * icon_r + 2 * pad;
    if (ph > height) ph = height;
    unsigned px0 = (width - pw) / 2, py0 = (height - ph) / 2;

    rect(&c, px0, py0, pw, ph, title_s * 2, panel);
    rect(&c, px0, py0 + title_s * 2, title_s, ph - title_s * 4, 0, accent); /* accent bar */
    unsigned icx = px0 + pad + icon_r, icy = py0 + pad + icon_r;
    disc(&c, icx, icy, icon_r, accent);
    unsigned is = icon_r / 5 ? icon_r / 5 : 1; /* icon glyph scale */
    char ig[2] = {d->icon, 0};
    text(&c, icx - (5 * is) / 2, icy - (7 * is) / 2, ig, is, dark);

    unsigned tx = px0 + tx_rel, ty = py0 + pad;
    text(&c, tx, ty, d->title, title_s, white);
    ty += title_s * 7 + title_s * 4;
    if (detail) { text(&c, tx, ty, detail, body_s, accent); ty += line_h; }
    for (int i = 0; i < 3; i++)
        if (d->body[i]) { text(&c, tx, ty, d->body[i], body_s, grey); ty += line_h; }
}
