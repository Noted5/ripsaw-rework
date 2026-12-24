/* ripsawctl: command-line tool for the Razer Ripsaw (1532:0D00).
 *   ripsawctl list    find the card, print identity and speed, test that interface 0 can be claimed
 *   ripsawctl probe   read the FPGA version (P1) and the ADV7604 id register (P2), nothing else
 *   ripsawctl release   release the ADV7604 reset (W1/W2, guarded), then read its id register
 *   ripsawctl rxreset   pulse the ADV7604 reset (W3-W5, guarded), wait 50 ms, read its id register
 *   ripsawctl rxstatus  read-only ADV7604 status (power, TMDS, cable, HDMI mode, size)
 *   ripsawctl i2cdump ADDR FROM COUNT   COUNT one-byte reads from FROM (hex); each must be on the allowlist
 *   ripsawctl i2cdump1 ADDR FROM COUNT  the same on I2C bus 1 (opcode 0x04)
 *   ripsawctl edid --dry-run FILE   print batch E (EDID load) for review; sends reads only
 *   ripsawctl edid --send FILE      send batch E (approved 2026-11-19), then read the EDID RAM back
 *   ripsawctl rxpower --dry-run     read every register batch P touches and print the planned writes
 *   ripsawctl rxpower --send        send batch P (approved 2026-11-19) if the card matches the dry run
 *   ripsawctl stream --dry-run      print batch F (FPGA format, stream start, 128 x 64 KiB reads, stop); reads only
 *   ripsawctl stream --send FILE [N] send batch F (approved 2026-11-19) with N x 64 KiB reads (default 128, max 1024); stream bytes go to FILE
 *   ripsawctl boardcfg --dry-run|--send  batch V1 (PCA9539A port 1 pin 7) from the values read now; reads only
 *   ripsawctl vxmode --dry-run|--send    batch V2 (VX8897 reset + SetAllOutputMode 1) from the values read now; reads only
 *   ripsawctl live --send FILE N   batch L (approved 2026-11-20): real capture start (no reg 0x08), N x 64 KiB to FILE, then idle
 *   ripsawctl run SECONDS [FRAME_FILE]  continuous capture (approved batches L/R), stats every second
 *   ripsawctl audiofmt --send       batch A: FPGA reg 0x07 := 0x0F (audio input), read before/after
 *   ripsawctl glreset --send        batch G1: GL730 reset pulse on PCA9539A pin 1.7 (guarded)
 *   ripsawctl glinit --send         batch G2: GL730 configuration (117 writes, guarded)
 *   ripsawctl glvol --send          batch G3: GL730 volume pairs := 0x00 (8 writes, guarded)
 *   ripsawctl txinit --send         batch T1: ADV7511 power-up (106 writes, guarded)
 *   ripsawctl txunmute --send       batch T2: ADV7511 0xD5 := 0x00 (guarded)
 *   ripsawctl txformat --send       batch T3: ADV7511 input format 4:2:2 (guarded)
 *   ripsawctl txcsc --send          batch T4: latch CSC red offset 0x1E/0x1F (guarded)
 *   ripsawctl glset REG VAL --send  one GL730 write (hex); must be on the allowlist (G2/G3/G4)
 *   ripsawctl codecinit --send      batch C1: TI AIC3101 codec start-up (reset pulse + 16 writes, guarded)
 *   ripsawctl audiomux --send       batch M1: PCA9539A P0 0x72 -> 0x71 (HDMI audio source, guarded)
 *   (EDID_FILE / FILE may be the word "rework": the built-in "Ripsaw rework" EDID)
 *   ripsawctl up [EDID_FILE]        full bring-up (libripsaw rs_bringup): video, audio, pass-through; only missing steps
 *   ripsawctl txaudio --send        batch T5: HDMI mode + pass-through audio (guarded)
 *   ripsawctl txup --send           pass-through bring-up T1 -> T2 -> T3 if the transmitter is down and a monitor is present
 *   ripsawctl txwatch SECONDS       supervise the pass-through: re-run txup after a monitor hot-plug reset
 *   ripsawctl capture FILE N   read N x 64 KiB from EP 0x83 into FILE; sends nothing to the card
 *   ripsawctl i2cget ADDR REG   one-byte I2C read (hex); refused unless on the allowlist
 * Every run writes a transcript to captures/transcripts/ (or --transcript FILE). */
#include <libusb.h>
#include <fcntl.h>
#ifdef __APPLE__
#include <mach/mach.h>
#endif
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#endif
#include <math.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <pthread.h>
#include <signal.h>

#include "capture.h"
#include "platform.h"

#include "allowlist.h"
#include "batch.h"
#include "batch_g.h"
#include "batch_t.h"
#include "tx.h"
#include "bringup.h"
#include "edid.h"
#include "session.h"
#include "latency.h"
#include "batch_p.h"
#include "led.h"
#include "ripsaw.h"
#include "usb.h"

/* SHA-256 of the 256-byte "Razer Ripsaw" EDID embedded in the Windows driver
 * (spec §3). The bytes are not in this repository; the file is loaded at run
 * time from re/extracted/ and must match this hash. */
#define RS_RIPSAW_EDID_SHA256 "e01e7501a633651b6a0fbc865ca1a128c55685ccc2572c38aa498b14502fab6b"

typedef struct {
    FILE *f;
    size_t bytes, ok, short_xfers, timeouts, errors, calls;
    size_t first_len[8];
} stream_stats;

static void stream_to_file(void *ctx, const uint8_t *data, size_t len, int status)
{
    stream_stats *st = ctx;
    if (st->calls < 8) st->first_len[st->calls] = len;
    st->calls++;
    if (len) {
        fwrite(data, 1, len, st->f);
        st->bytes += len;
    }
    if (status == RS_OK) {
        st->ok++;
        if (len < 65536) st->short_xfers++;
    } else if (status == RS_ERR_TIMEOUT) st->timeouts++;
    else st->errors++;
}

static void print_batch(const rs_batch *b)
{
    for (size_t k = 0; k < b->n; k++) {
        const rs_step *sp = &b->step[k];
        if (sp->kind == RS_STEP_WRITE) {
            printf("  %zu WRITE ", k);
            for (int q = 0; q < sp->len; q++) printf("%02x ", sp->pkt[q]);
            printf("  %s\n", sp->note);
        } else if (sp->kind == RS_STEP_SLEEP) printf("  %zu SLEEP %u ms  %s\n", k, sp->ms, sp->note);
        else if (sp->kind == RS_STEP_EXPECT)
            printf("  %zu EXPECT i2c 0x%02X reg 0x%02X == 0x%02X  %s\n", k, sp->addr8, sp->reg, sp->value, sp->note);
        else if (sp->kind == RS_STEP_POLL)
            printf("  %zu POLL i2c 0x%02X reg 0x%02X bits 0x%02X\n", k, sp->addr8, sp->reg, sp->mask);
        else printf("  %zu STREAM %u x %zu\n", k, sp->count, sp->size);
    }
}

/* ---- continuous capture (run) ---- */
#define RS_FRAME_BYTES (1920u * 1080u * 2u)
static void up_log(void *ctx, const char *line) { (void)ctx; printf("  %s\n", line); fflush(stdout); }

static volatile int g_stop = 0;
static void on_sigint(int sig) { (void)sig; g_stop = 1; }

typedef struct {
    rs_transport *t;
    rs_assembler *a;
    int status;
    size_t bytes, xfer_ok, xfer_timeout, xfer_err;
} io_ctx;

static void io_sink(void *c, const uint8_t *data, size_t len, int status)
{
    io_ctx *x = c;
    if (status == RS_OK) x->xfer_ok++;
    else if (status == RS_ERR_TIMEOUT) x->xfer_timeout++;
    else x->xfer_err++;
    if (len) { x->bytes += len; rs_asm_feed(x->a, data, len); }
}

static void side_to_file(void *ctx, const uint8_t *p, size_t n) { fwrite(p, 1, n, (FILE *)ctx); }

static void *io_thread(void *c)
{
    io_ctx *x = c;
    rs_plat_stream_thread();
    size_t sz = 65536; /* experiment knob RS_XFER_KB, default 64 KiB */
    const char *ev = getenv("RS_XFER_KB");
    if (ev) { long v = strtol(ev, NULL, 10); if (v >= 16 && v <= 1024) sz = (size_t)v * 1024u; }
    x->status = x->t->stream_run(x->t, 0x83, sz, 1000, io_sink, x, &g_stop);
    g_stop = 1;
    return NULL;
}

static const char *speed_name(int s)
{
    switch (s) {
    case LIBUSB_SPEED_HIGH: return "high speed (480 Mb/s)";
    case LIBUSB_SPEED_SUPER: return "SuperSpeed (5 Gb/s)";
    case LIBUSB_SPEED_SUPER_PLUS: return "SuperSpeed+ (10 Gb/s)";
    case LIBUSB_SPEED_FULL: return "full speed (12 Mb/s)";
    default: return "unknown";
    }
}

/* Whole number in [lo, hi] with nothing after it; 0 on success. */
/* ---- batch C (docs/batches/C-cec-listen.md): ADV7604 CEC map 0x80, R13 reads and listen-only C2 ---- */
#define CEC 0x80
static int cec_dump(rs_transport *t, uint8_t regs[0x30])
{
    int r = RS_OK;
    for (int k = 0; k < 0x30 && r == RS_OK; k++) r = rs_i2c_read8(t, CEC, (uint8_t)k, &regs[k]);
    printf("CEC map 0x00..0x2F (%s):", rs_status_name(r));
    for (int k = 0; k < 0x30; k++) printf("%s%02X", k % 16 ? " " : "\n  ", regs[k]);
    printf("\n");
    return r;
}

static int cec_cmd(rs_transport *t, int seconds)
{
    uint8_t regs[0x30];
    int r = cec_dump(t, regs);
    if (r != RS_OK || seconds == 0) return r == RS_OK ? 0 : 1;
    /* guard: exactly the power-on values read in C1 (2026-11-25): powered down, receive and transmit
     * off, the chip's default address filter (slot 0 = 15, broadcasts only) */
    if (regs[0x2A] != 0x3E || regs[0x26] != 0x00 || regs[0x11] != 0x00 || regs[0x27] != 0x10 || regs[0x28] != 0xFF ||
        regs[0x29] != 0x0F) {
        printf("guard: CEC block not in its power-on state (0x2A=%02X 0x26=%02X 0x11=%02X 0x27=%02X 0x28=%02X 0x29=%02X). Nothing sent.\n",
               regs[0x2A], regs[0x26], regs[0x11], regs[0x27], regs[0x28], regs[0x29]);
        return 1;
    }
    signal(SIGINT, on_sigint);
    g_stop = 0;
    r = rs_i2c_write8(t, CEC, 0x2A, 0x3F); /* C-PWR */
    printf("C-PWR (0x2A := 3F): %s\n", rs_status_name(r));
    if (r == RS_OK) { r = rs_i2c_write8(t, CEC, 0x26, 0x01); printf("C-RX (0x26 := 01): %s\n", rs_status_name(r)); }
    unsigned frames = 0;
    if (r == RS_OK) {
        printf("listening %d s (Ctrl-C stops early). Turn the console off and on now.\n", seconds);
        fflush(stdout);
        uint64_t t0 = rs_monotonic_ns(), end = t0 + (uint64_t)seconds * (uint64_t)1000000000, next_note = t0 + 10000000000ull;
        while (!g_stop && rs_monotonic_ns() < end) {
            uint8_t len = 0;
            if ((r = rs_i2c_read8(t, CEC, 0x25, &len)) != RS_OK) break;
            len &= 0x1f;
            if (len) {
                uint8_t b[16] = {0};
                unsigned n = len > 16 ? 16 : len;
                for (unsigned k = 0; k < n && r == RS_OK; k++) r = rs_i2c_read8(t, CEC, (uint8_t)(0x15 + k), &b[k]);
                if (r != RS_OK) break;
                frames++;
                printf("%7.2f s  frame %u, %u bytes:", (double)(rs_monotonic_ns() - t0) / 1e9, frames, len);
                for (unsigned k = 0; k < n; k++) printf(" %02X", b[k]);
                printf("  (from %X to %X%s)\n", b[0] >> 4, b[0] & 15, (b[0] & 15) == 15 ? ", broadcast" : "");
                fflush(stdout);
                if ((r = rs_i2c_write8(t, CEC, 0x26, 0x01)) != RS_OK) break; /* C-RX: re-arm */
            }
            if (rs_monotonic_ns() >= next_note) {
                printf("%7.0f s  %u frames so far\n", (double)(rs_monotonic_ns() - t0) / 1e9, frames);
                fflush(stdout);
                next_note += 10000000000ull;
            }
            struct timespec p = {0, 50000000L};
            nanosleep(&p, NULL);
        }
        if (r != RS_OK) printf("stopped: %s\n", rs_status_name(r));
    }
    /* always back to the power-on state */
    int r1 = rs_i2c_write8(t, CEC, 0x26, 0x00); /* C-RXOFF */
    int r2 = rs_i2c_write8(t, CEC, 0x2A, 0x3E); /* C-OFF: power-on value */
    printf("C-RXOFF: %s, C-OFF: %s. Frames received: %u\n", rs_status_name(r1), rs_status_name(r2), frames);
    uint8_t after[0x30];
    cec_dump(t, after);
    return (r == RS_OK && r1 == RS_OK && r2 == RS_OK) ? 0 : 1;
}

/* C3: one header-only poll from 15 to 4, then to 8; reports what the chip shows afterwards. */
static int cec_poll(rs_transport *t)
{
    uint8_t regs[0x30];
    int r = cec_dump(t, regs);
    if (r != RS_OK) return 1;
    if (regs[0x2A] != 0x3E || regs[0x26] != 0x00 || regs[0x11] != 0x00 || regs[0x27] != 0x10 || regs[0x28] != 0xFF ||
        regs[0x29] != 0x0F || regs[0x10] != 0x00 || regs[0x12] != 0x13) {
        printf("guard: CEC block not in its power-on state. Nothing sent.\n");
        return 1;
    }
    r = rs_i2c_write8(t, CEC, 0x2A, 0x3F); /* C-PWR */
    printf("C-PWR (0x2A := 3F): %s\n", rs_status_name(r));
    static const uint8_t hdr[2] = {0xF4, 0xF8};
    for (int k = 0; k < 2 && r == RS_OK; k++) {
        uint8_t io4d = 0, x11 = 0, x14 = 0;
        r = rs_i2c_read8(t, 0x40, 0x4D, &io4d);
        printf("poll 15 -> %X: before IO 0x4D=%02X\n", hdr[k] & 15, io4d);
        if (r == RS_OK) r = rs_i2c_write8(t, CEC, 0x00, hdr[k]); /* C-TXB4 / C-TXB8 */
        if (r == RS_OK) r = rs_i2c_write8(t, CEC, 0x10, 0x01);   /* C-TXL */
        if (r == RS_OK) r = rs_i2c_write8(t, CEC, 0x11, 0x01);   /* C-TXGO */
        if (r != RS_OK) { printf("  write failed: %s\n", rs_status_name(r)); break; }
        uint64_t t0 = rs_monotonic_ns();
        int last = -1;
        while (r == RS_OK && rs_monotonic_ns() - t0 < 500000000ull) {
            r = rs_i2c_read8(t, CEC, 0x11, &x11);
            if (r == RS_OK) r = rs_i2c_read8(t, CEC, 0x14, &x14);
            if (r == RS_OK) r = rs_i2c_read8(t, 0x40, 0x4D, &io4d);
            int now = (x11 << 16) | (x14 << 8) | io4d;
            if (now != last) {
                printf("  %4.0f ms: CEC 0x11=%02X 0x14=%02X  IO 0x4D=%02X\n", (double)(rs_monotonic_ns() - t0) / 1e6, x11, x14, io4d);
                last = now;
            }
            struct timespec p = {0, 10000000L};
            nanosleep(&p, NULL);
        }
        int r3 = rs_i2c_write8(t, CEC, 0x11, 0x00); /* C-TXOFF */
        printf("  C-TXOFF: %s\n", rs_status_name(r3));
        if (r == RS_OK) r = r3;
    }
    int r2 = rs_i2c_write8(t, CEC, 0x2A, 0x3E); /* C-OFF */
    printf("C-OFF: %s\n", rs_status_name(r2));
    cec_dump(t, regs);
    return (r == RS_OK && r2 == RS_OK) ? 0 : 1;
}

/* C4: CEC interrupt mask on (IO 0x50), two polls and a listen with the result latched in IO 0x4D,
 * then clear, mask off, power down. */
static void cec_watch(rs_transport *t, uint64_t ms, int *last, uint64_t t0, int *r)
{
    uint64_t start = rs_monotonic_ns();
    while (*r == RS_OK && !g_stop && rs_monotonic_ns() - start < ms * 1000000ull) {
        uint8_t raw = 0, st = 0, x11 = 0, x14 = 0, x25 = 0;
        *r = rs_i2c_read8(t, 0x40, 0x4C, &raw);
        if (*r == RS_OK) *r = rs_i2c_read8(t, 0x40, 0x4D, &st);
        if (*r == RS_OK) *r = rs_i2c_read8(t, CEC, 0x11, &x11);
        if (*r == RS_OK) *r = rs_i2c_read8(t, CEC, 0x14, &x14);
        if (*r == RS_OK) *r = rs_i2c_read8(t, CEC, 0x25, &x25);
        if (*r != RS_OK) break;
        int now = (raw << 24) | (st << 16) | (x11 << 12) | (x14 << 4) | (x25 & 0x1f);
        if (now != *last) {
            printf("  %8.3f s: IO 0x4C=%02X 0x4D=%02X  CEC 0x11=%02X 0x14=%02X 0x25=%02X\n",
                   (double)(rs_monotonic_ns() - t0) / 1e9, raw, st, x11, x14, x25);
            fflush(stdout);
            *last = now;
        }
        if (x25 & 0x1f) {
            unsigned n = x25 & 0x1f;
            uint8_t b[16] = {0};
            if (n > 16) n = 16;
            for (unsigned k = 0; k < n && *r == RS_OK; k++) *r = rs_i2c_read8(t, CEC, (uint8_t)(0x15 + k), &b[k]);
            printf("  frame:");
            for (unsigned k = 0; k < n; k++) printf(" %02X", b[k]);
            printf("  (from %X to %X)\n", b[0] >> 4, b[0] & 15);
            if (*r == RS_OK) *r = rs_i2c_write8(t, CEC, 0x26, 0x01); /* C-RX: re-arm */
        }
        struct timespec p = {0, 10000000L};
        nanosleep(&p, NULL);
    }
}

static int cec_probe(rs_transport *t, int seconds)
{
    uint8_t regs[0x30], io[5];
    int r = cec_dump(t, regs);
    for (int k = 0; k < 5 && r == RS_OK; k++) r = rs_i2c_read8(t, 0x40, (uint8_t)(0x4C + k), &io[k]);
    if (r != RS_OK) return 1;
    printf("IO 0x4C..0x50: %02X %02X %02X %02X %02X\n", io[0], io[1], io[2], io[3], io[4]);
    if (io[0] || io[1] || io[2] || io[3] || io[4] || regs[0x2A] != 0x3E || regs[0x26] != 0x00 || regs[0x11] != 0x00 ||
        regs[0x27] != 0x10 || regs[0x28] != 0xFF || regs[0x29] != 0x0F || regs[0x12] != 0x13 ||
        (regs[0x00] != 0x00 && regs[0x00] != 0xF8) || (regs[0x10] != 0x00 && regs[0x10] != 0x01)) {
        printf("guard: not in the expected state. Nothing sent.\n");
        return 1;
    }
    signal(SIGINT, on_sigint);
    g_stop = 0;
    uint64_t t0 = rs_monotonic_ns();
    int last = -1;
    r = rs_i2c_write8(t, 0x40, 0x50, 0x0F); /* I-MASK */
    printf("I-MASK (IO 0x50 := 0F): %s\n", rs_status_name(r));
    if (r == RS_OK) { r = rs_i2c_write8(t, CEC, 0x2A, 0x3F); printf("C-PWR (0x2A := 3F): %s\n", rs_status_name(r)); }
    cec_watch(t, 100, &last, t0, &r);
    static const uint8_t hdr[2] = {0xF4, 0xF8};
    for (int k = 0; k < 2 && r == RS_OK; k++) {
        printf("poll 15 -> %X\n", hdr[k] & 15);
        r = rs_i2c_write8(t, CEC, 0x00, hdr[k]);              /* C-TXB4 / C-TXB8 */
        if (r == RS_OK) r = rs_i2c_write8(t, CEC, 0x10, 0x01); /* C-TXL */
        if (r == RS_OK) r = rs_i2c_write8(t, CEC, 0x11, 0x01); /* C-TXGO */
        cec_watch(t, 500, &last, t0, &r);
        int r3 = rs_i2c_write8(t, CEC, 0x11, 0x00); /* C-TXOFF */
        printf("  C-TXOFF: %s\n", rs_status_name(r3));
        if (r == RS_OK) r = r3;
    }
    if (r == RS_OK) {
        r = rs_i2c_write8(t, CEC, 0x26, 0x01); /* C-RX */
        printf("C-RX: %s. Listening %d s: switch the console off and on now.\n", rs_status_name(r), seconds);
        fflush(stdout);
        cec_watch(t, (uint64_t)seconds * (uint64_t)1000, &last, t0, &r);
    }
    if (r != RS_OK) printf("stopped early: %s\n", rs_status_name(r));
    /* always clean up, whatever happened */
    int c1 = rs_i2c_write8(t, CEC, 0x26, 0x00); /* C-RXOFF */
    int c2 = rs_i2c_write8(t, 0x40, 0x4E, 0x0F); /* I-CLR */
    int c3 = rs_i2c_write8(t, 0x40, 0x50, 0x00); /* I-MASK0 */
    int c4 = rs_i2c_write8(t, CEC, 0x2A, 0x3E); /* C-OFF */
    printf("C-RXOFF %s, I-CLR %s, I-MASK0 %s, C-OFF %s\n", rs_status_name(c1), rs_status_name(c2), rs_status_name(c3),
           rs_status_name(c4));
    cec_dump(t, regs);
    for (int k = 0; k < 5; k++) rs_i2c_read8(t, 0x40, (uint8_t)(0x4C + k), &io[k]);
    printf("IO 0x4C..0x50 after: %02X %02X %02X %02X %02X\n", io[0], io[1], io[2], io[3], io[4]);
    return (r == RS_OK && !c1 && !c2 && !c3 && !c4) ? 0 : 1;
}

static int parse_int(const char *v, long lo, long hi, int *out)
{
    if (v == NULL || *v == '\0') return -1;
    char *end = NULL;
    errno = 0;
    long x = strtol(v, &end, 10);
    if (errno != 0 || *end != '\0' || x < lo || x > hi) return -1;
    *out = (int)x;
    return 0;
}

static int usage(void)
{
    fprintf(stderr, "usage: ripsawctl [--transcript FILE] list|probe|release|rxreset|rxstatus|i2cget ADDR REG|i2cdump ADDR FROM COUNT|i2cdump1 ADDR FROM COUNT (bus 1)|edid --dry-run|--send FILE|rxpower --dry-run|--send|stream --dry-run|--send FILE [N]|boardcfg --dry-run|--send|vxmode --dry-run|--send|capture FILE N|live --send FILE N|run SECONDS [FRAME_FILE]|audiofmt --send|glreset --send|glinit --send|glvol --send|txinit --send|txunmute --send|txformat --send|txcsc --send|glset REG VAL --send|codecinit --send|audiomux --send|up [EDID_FILE]|session SECONDS [EDID_FILE]|latency SECONDS|cycles N|txaudio --send|txup --send|txwatch SECONDS|ledread|led PRESET [--brightness 0-100] --send|ledtour SECONDS --send|leddim SECONDS --send|cpadjust BRIGHTNESS CONTRAST SATURATION --send|volume CAPTURE%% PASSTHROUGH%% --send (console)|auxvolume CAPTURE%% PASSTHROUGH%% --send (3.5 mm)|cecread|ceclisten SECONDS --send|cecpoll --send|cecprobe SECONDS --send|lagtrace SECONDS OUT.csv [--all]\n");
    return 2;
}

/* ---- libripsaw session demo: `ripsawctl session SECONDS [EDID_FILE]` ---- */
typedef struct { uint64_t video, audio_frames; double audio_sq; uint64_t audio_n; } sess_stats;
static void sess_video(void *ctx, const rs_video_frame *f)
{
    sess_stats *ss = ctx;
    ss->video++;
    /* optional: RS_FRAME_DIR keeps the latest frame of each mode as <dir>/frame-WxH.uyvy (rewritten once a second) */
    const char *dir = getenv("RS_FRAME_DIR");
    if (dir && ss->video % 60 == 0) {
        char path[1024];
        snprintf(path, sizeof path, "%s/frame-%ux%u.uyvy", dir, f->width, f->height);
        FILE *fp = fopen(path, "wb");
        if (fp) { fwrite(f->data, 1, f->len, fp); fclose(fp); }
    }
}
static void sess_audio(void *ctx, const rs_audio_buffer *a)
{
    sess_stats *ss = ctx;
    ss->audio_frames += a->frames;
    for (size_t i = 0; i < a->frames * a->channels; i++) { ss->audio_sq += (double)a->pcm[i] * a->pcm[i]; ss->audio_n++; }
}
static void sess_state(void *ctx, rs_state st, int status, const char *detail)
{
    (void)ctx;
    struct timespec rt;
    clock_gettime(CLOCK_REALTIME, &rt);
    struct tm tmv;
    localtime_r(&rt.tv_sec, &tmv);
    char hms[16];
    strftime(hms, sizeof hms, "%H:%M:%S", &tmv);
    printf("%s.%03ld state: %s (%s) %s\n", hms, rt.tv_nsec / 1000000L, rs_state_name(st), rs_status_name(status), detail ? detail : "");
    fflush(stdout);
}
static void sess_log(void *ctx, const char *line) { (void)ctx; printf("  %s\n", line); fflush(stdout); }

static int cmd_session(int nargs, const char **args, const char *tpath)
{
    if (nargs < 1 || nargs > 2) return usage();
    long secs = strtol(args[0], NULL, 10);
    if (secs <= 0 || secs > 86400) return usage();
    sess_stats ss;
    memset(&ss, 0, sizeof ss);
    char tdef[256];
    if (!tpath) {
        time_t now = time(NULL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        strftime(tdef, sizeof tdef, "captures/transcripts/%Y-%m-%d-%H%M%S-session.txt", &tmv);
        tpath = tdef;
    }
    const char *twe = getenv("RS_TX_WATCH");
    const char *earg = nargs == 2 ? args[1] : "re/extracted/edid_0x56e00.bin";
    int erework = strcmp(earg, "rework") == 0;
    rs_session_config cfg = {erework ? NULL : earg, tpath, 0, twe && strcmp(twe, "0") == 0, getenv("RS_LED") && strcmp(getenv("RS_LED"), "0") == 0, NULL, NULL, erework};
    rs_session_callbacks cb = {sess_video, sess_audio, sess_state, sess_log, &ss};
    rs_session *s = rs_session_create(&cfg, &cb);
    if (!s) { fprintf(stderr, "session create failed (EDID file missing or not verified)\n"); return 1; }
    signal(SIGINT, on_sigint);
    g_stop = 0;
    rs_session_start(s);
    uint64_t t0 = rs_monotonic_ns();
    uint64_t last_v = 0;
    for (long k = 0; k < secs && !g_stop; k++) {
        struct timespec one = {1, 0};
        nanosleep(&one, NULL);
        rs_session_counters c;
        rs_session_get_counters(s, &c);
        printf("%4ld s  %-10s fps %3llu  frames %7llu rejected %llu drops %llu id_gaps %llu  audio %8llu frames  usb to/err %llu/%llu  recov %llu tx %llu\n",
               k + 1, rs_state_name(rs_session_state(s)), (unsigned long long)(ss.video - last_v), (unsigned long long)c.frames,
               (unsigned long long)c.frames_rejected, (unsigned long long)c.ring_drops, (unsigned long long)c.id_gaps,
               (unsigned long long)c.audio_frames, (unsigned long long)c.usb_timeouts, (unsigned long long)c.usb_errors,
               (unsigned long long)c.recoveries, (unsigned long long)c.tx_reinits);
        fflush(stdout);
        last_v = ss.video;
    }
    rs_session_stop(s);
    double secs_run = (double)(rs_monotonic_ns() - t0) / 1e9;
    rs_session_counters c;
    rs_session_get_counters(s, &c);
    printf("session: %.1f s, %llu video frames delivered, %llu audio frames (%.0f/s), audio rms %.1f, starts %llu, recoveries %llu\n",
           secs_run, (unsigned long long)ss.video, (unsigned long long)ss.audio_frames, (double)ss.audio_frames / secs_run,
           ss.audio_n ? sqrt(ss.audio_sq / (double)ss.audio_n) : 0.0, (unsigned long long)c.starts, (unsigned long long)c.recoveries);
    printf("transcript: %s\n", tpath);
    rs_session_destroy(s);
    return 0;
}

/* ---- capture latency: `ripsawctl latency SECONDS` with tools/latency/clock.html on the Ripsaw display ---- */
#define LAT_MAX 100000
typedef struct { double ms[LAT_MAX]; size_t n; uint64_t frames, undecoded; } lat_stats;
static int cmp_dbl(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static void lat_video(void *ctx, const rs_video_frame *f)
{
    lat_stats *ls = ctx;
    ls->frames++;
    uint32_t code = 0;
    if (!rs_latency_decode(f->data, f->width, f->height, &code)) { ls->undecoded++; return; }
    struct timespec rt;
    clock_gettime(CLOCK_REALTIME, &rt);
    uint64_t mono_now = rs_monotonic_ns();
    double rt_ms = (double)rt.tv_sec * 1000.0 + (double)rt.tv_nsec / 1e6;
    double done_ms = rt_ms - (double)(mono_now - f->t_ns) / 1e6; /* wall time the frame was completed */
    uint32_t low = (uint32_t)((uint64_t)done_ms & 0xFFFFFFFFu);
    double lat = (double)(int32_t)(low - code) + (done_ms - (double)(uint64_t)done_ms);
    if (ls->n < LAT_MAX) ls->ms[ls->n++] = lat;
}

/* ---- lag trace: `ripsawctl lagtrace SECONDS OUT.csv` (normal approved stream, nothing new sent).
 * For every frame showing the counter of tools/latency/vsync-counter: counter, first-byte and
 * completion time, both on the mach host clock (CLOCK_UPTIME_RAW) used by Apple's presentedTime. */
typedef struct { FILE *f; uint64_t frames, decoded; int all; } lagtrace_ctx;
static void lagtrace_video(void *ctx, const rs_video_frame *f)
{
    lagtrace_ctx *lc = ctx;
    lc->frames++;
    uint32_t code = 0;
    if (!rs_latency_decode(f->data, f->width, f->height, &code)) {
        if (!lc->all) return;
        code = 0; /* no counter on screen: logged with counter 0 (timing only) */
    } else lc->decoded++;
#ifdef __APPLE__
    int64_t off = (int64_t)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - (int64_t)rs_monotonic_ns();
#else
    int64_t off = 0; /* vsync-counter is a Mac tool: elsewhere the times stay on rs_monotonic_ns */
#endif
    fprintf(lc->f, "%u,%lld,%lld\n", code, (long long)((int64_t)f->t_start_ns + off), (long long)((int64_t)f->t_ns + off));
}

static int cmd_lagtrace(int nargs, const char **args, const char *tpath)
{
    if (nargs != 2 && !(nargs == 3 && strcmp(args[2], "--all") == 0)) return usage();
    long secs = strtol(args[0], NULL, 10);
    if (secs <= 0 || secs > 600) return usage();
    lagtrace_ctx lc = {fopen(args[1], "w"), 0, 0, nargs == 3};
    if (!lc.f) { perror(args[1]); return 1; }
    fprintf(lc.f, "counter,first_byte_ns,complete_ns\n");
    char tdef[256];
    if (!tpath) {
        time_t now = time(NULL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        strftime(tdef, sizeof tdef, "captures/transcripts/%Y-%m-%d-%H%M%S-lagtrace.txt", &tmv);
        tpath = tdef;
    }
    rs_session_config cfg = {NULL, tpath, 0, 0, 1, NULL, NULL, 1};
    rs_session_callbacks cb = {lagtrace_video, NULL, sess_state, NULL, &lc};
    rs_session *s = rs_session_create(&cfg, &cb);
    if (!s) { fprintf(stderr, "session create failed\n"); fclose(lc.f); return 1; }
    signal(SIGINT, on_sigint);
    g_stop = 0;
    rs_session_start(s);
    for (long k = 0; k < secs && !g_stop; k++) { struct timespec one = {1, 0}; nanosleep(&one, NULL); }
    rs_session_stop(s);
    rs_session_destroy(s);
    fclose(lc.f);
    printf("frames %llu, with the counter %llu, written to %s (transcript %s)\n", (unsigned long long)lc.frames,
           (unsigned long long)lc.decoded, args[1], tpath);
    return (lc.decoded || lc.all) ? 0 : 1;
}

static int cmd_latency(int nargs, const char **args, const char *tpath)
{
    if (nargs != 1) return usage();
    long secs = strtol(args[0], NULL, 10);
    if (secs <= 0 || secs > 3600) return usage();
    static lat_stats ls;
    memset(&ls, 0, sizeof ls);
    char tdef[256];
    if (!tpath) {
        time_t now = time(NULL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        strftime(tdef, sizeof tdef, "captures/transcripts/%Y-%m-%d-%H%M%S-latency.txt", &tmv);
        tpath = tdef;
    }
    rs_session_config cfg = {"re/extracted/edid_0x56e00.bin", tpath, 0, 0, 1, NULL, NULL, 0};
    rs_session_callbacks cb = {lat_video, NULL, sess_state, NULL, &ls};
    rs_session *s = rs_session_create(&cfg, &cb);
    if (!s) { fprintf(stderr, "session create failed\n"); return 1; }
    signal(SIGINT, on_sigint);
    g_stop = 0;
    rs_session_start(s);
    for (long k = 0; k < secs && !g_stop; k++) { struct timespec one = {1, 0}; nanosleep(&one, NULL); }
    rs_session_stop(s);
    rs_session_destroy(s);
    printf("frames %llu, decoded %zu, undecoded %llu\n", (unsigned long long)ls.frames, ls.n, (unsigned long long)ls.undecoded);
    if (ls.n == 0) { printf("no clock decoded: is tools/latency/clock.html full screen on the Ripsaw display?\n"); return 1; }
    qsort(ls.ms, ls.n, sizeof ls.ms[0], cmp_dbl);
    double sum = 0;
    for (size_t i = 0; i < ls.n; i++) sum += ls.ms[i];
    printf("capture latency (clock drawn on the Mac -> frame complete in libripsaw), ms: min %.1f  median %.1f  mean %.1f  p95 %.1f  max %.1f\n",
           ls.ms[0], ls.ms[ls.n / 2], sum / (double)ls.n, ls.ms[(size_t)((double)ls.n * 0.95)], ls.ms[ls.n - 1]);
    printf("transcript: %s\n", tpath);
    return 0;
}

/* ---- leak test: `ripsawctl cycles N` = N x (create, start, stream ~1 s, stop, destroy) ---- */
#if defined(__APPLE__)
static unsigned count_threads(void)
{
    thread_act_array_t th;
    mach_msg_type_number_t n = 0;
    if (task_threads(mach_task_self(), &th, &n) != KERN_SUCCESS) return 0;
    for (mach_msg_type_number_t i = 0; i < n; i++) mach_port_deallocate(mach_task_self(), th[i]);
    vm_deallocate(mach_task_self(), (vm_address_t)th, n * sizeof th[0]);
    return n;
}
static unsigned count_fds(void)
{
    unsigned n = 0;
    for (int fd = 0; fd < 4096; fd++) if (fcntl(fd, F_GETFD) != -1) n++;
    return n;
}
static double rss_mb(void)
{
    mach_task_basic_info_data_t info;
    mach_msg_type_number_t cnt = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info, &cnt) != KERN_SUCCESS) return 0;
    return (double)info.resident_size / 1048576.0;
}
#elif defined(_WIN32)
static unsigned count_threads(void)
{
    unsigned n = 0;
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (h == INVALID_HANDLE_VALUE) return 0;
    THREADENTRY32 te;
    te.dwSize = sizeof te;
    for (BOOL ok = Thread32First(h, &te); ok; ok = Thread32Next(h, &te))
        if (te.th32OwnerProcessID == GetCurrentProcessId()) n++;
    CloseHandle(h);
    return n;
}
static unsigned count_fds(void) /* open handles */
{
    DWORD n = 0;
    return GetProcessHandleCount(GetCurrentProcess(), &n) ? (unsigned)n : 0;
}
static double rss_mb(void)
{
    PROCESS_MEMORY_COUNTERS pmc;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) return 0;
    return (double)pmc.WorkingSetSize / 1048576.0;
}
#else
static unsigned count_threads(void) { return 0; } /* not measured on this platform */
static unsigned count_fds(void) { return 0; }
static double rss_mb(void) { return 0; }
#endif
static void cyc_video(void *ctx, const rs_video_frame *f) { (void)f; (*(uint64_t *)ctx)++; }

static int cmd_cycles(int nargs, const char **args, const char *tpath)
{
    if (nargs != 1) return usage();
    long n = strtol(args[0], NULL, 10);
    if (n <= 0 || n > 10000) return usage();
    char tdef[256];
    if (!tpath) {
        time_t now = time(NULL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        strftime(tdef, sizeof tdef, "captures/transcripts/%Y-%m-%d-%H%M%S-cycles.txt", &tmv);
        tpath = tdef;
    }
    unsigned th0 = count_threads(), fd0 = count_fds();
    double rss0 = rss_mb();
    printf("before: threads %u, fds %u, rss %.1f MB\n", th0, fd0, rss0);
    long ok = 0;
    uint64_t total_frames = 0;
    for (long k = 1; k <= n; k++) {
        uint64_t frames = 0;
        rs_session_config cfg = {"re/extracted/edid_0x56e00.bin", tpath, 0, 0, 1, NULL, NULL, 0};
        rs_session_callbacks cb = {cyc_video, NULL, NULL, NULL, &frames};
        rs_session *s = rs_session_create(&cfg, &cb);
        if (!s) { printf("cycle %ld: create failed\n", k); return 1; }
        rs_session_start(s);
        for (int w = 0; w < 100 && frames < 30; w++) { struct timespec q = {0, 100000000L}; nanosleep(&q, NULL); }
        rs_session_stop(s);
        rs_session_destroy(s);
        total_frames += frames;
        if (frames >= 30) ok++;
        else printf("cycle %ld: only %llu frames\n", k, (unsigned long long)frames);
        if (k % 10 == 0 || k == n) {
            printf("cycle %4ld: ok %ld, threads %u, fds %u, rss %.1f MB\n", k, ok, count_threads(), count_fds(), rss_mb());
            fflush(stdout);
        }
    }
    printf("after: threads %u (before %u), fds %u (before %u), rss %.1f MB (before %.1f); %ld/%ld cycles streamed >= 30 frames, %llu frames total\n",
           count_threads(), th0, count_fds(), fd0, rss_mb(), rss0, ok, n, (unsigned long long)total_frames);
    printf("transcript: %s\n", tpath);
    return ok == n ? 0 : 1;
}

int main(int argc, char **argv)
{
    const char *tpath = NULL, *cmd = NULL, *args[4] = {NULL, NULL, NULL, NULL};
    int nargs = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--transcript") == 0 && i + 1 < argc) tpath = argv[++i];
        else if (!cmd) cmd = argv[i];
        else if (nargs < 4) args[nargs++] = argv[i];
        else return usage();
    }
    if (!cmd) return usage();
    if (strcmp(cmd, "session") == 0) return cmd_session(nargs, args, tpath);
    if (strcmp(cmd, "latency") == 0) return cmd_latency(nargs, args, tpath);
    if (strcmp(cmd, "lagtrace") == 0) return cmd_lagtrace(nargs, args, tpath);
    if (strcmp(cmd, "cycles") == 0) return cmd_cycles(nargs, args, tpath);
    int is_get = strcmp(cmd, "i2cget") == 0;
    int is_dump1 = strcmp(cmd, "i2cdump1") == 0;
    int is_dump = strcmp(cmd, "i2cdump") == 0 || is_dump1;
    int is_edid = strcmp(cmd, "edid") == 0;
    int is_rxpower = strcmp(cmd, "rxpower") == 0;
    int is_stream = strcmp(cmd, "stream") == 0;
    int is_v1 = strcmp(cmd, "boardcfg") == 0;
    int is_v2 = strcmp(cmd, "vxmode") == 0;
    int is_capture = strcmp(cmd, "capture") == 0;
    int is_live = strcmp(cmd, "live") == 0;
    int is_run = strcmp(cmd, "run") == 0;
    int is_afmt = strcmp(cmd, "audiofmt") == 0;
    int is_glreset = strcmp(cmd, "glreset") == 0;
    int is_glinit = strcmp(cmd, "glinit") == 0;
    int is_glvol = strcmp(cmd, "glvol") == 0;
    int is_txinit = strcmp(cmd, "txinit") == 0;
    int is_txunmute = strcmp(cmd, "txunmute") == 0;
    int is_txformat = strcmp(cmd, "txformat") == 0;
    int is_txcsc = strcmp(cmd, "txcsc") == 0;
    int is_txup = strcmp(cmd, "txup") == 0;
    int is_txaudio = strcmp(cmd, "txaudio") == 0;
    int is_glset = strcmp(cmd, "glset") == 0;
    int is_codecinit = strcmp(cmd, "codecinit") == 0;
    int is_audiomux = strcmp(cmd, "audiomux") == 0;
    int is_up = strcmp(cmd, "up") == 0;
    int is_txwatch = strcmp(cmd, "txwatch") == 0;
    int is_release = strcmp(cmd, "release") == 0;
    int is_rxreset = strcmp(cmd, "rxreset") == 0;
    int is_rxstatus = strcmp(cmd, "rxstatus") == 0;
    int is_ledread = strcmp(cmd, "ledread") == 0;
    int is_cecread = strcmp(cmd, "cecread") == 0;
    int is_ceclisten = strcmp(cmd, "ceclisten") == 0;
    int is_cecpoll = strcmp(cmd, "cecpoll") == 0;
    int is_cecprobe = strcmp(cmd, "cecprobe") == 0;
    int is_led = strcmp(cmd, "led") == 0;
    int is_leddim = strcmp(cmd, "leddim") == 0; /* batch L3 step 1: green steady at 100 / 30 / 70 % */
    int is_ledtour = strcmp(cmd, "ledtour") == 0;
    int is_cpadjust = strcmp(cmd, "cpadjust") == 0;
    int is_auxvol = strcmp(cmd, "auxvolume") == 0;
    int is_volume = strcmp(cmd, "volume") == 0 || is_auxvol;
    if (strcmp(cmd, "list") != 0 && strcmp(cmd, "probe") != 0 && !is_get && !is_release && !is_rxreset &&
        !is_rxstatus && !is_dump && !is_edid && !is_rxpower && !is_stream && !is_v1 && !is_v2 && !is_capture && !is_live && !is_run && !is_afmt && !is_glreset && !is_glinit && !is_glvol && !is_txinit && !is_txunmute && !is_txformat && !is_txcsc && !is_txup && !is_txwatch && !is_txaudio && !is_glset && !is_codecinit && !is_audiomux && !is_up && !is_ledread && !is_led && !is_ledtour && !is_leddim && !is_cpadjust && !is_volume && !is_cecread && !is_ceclisten && !is_cecpoll && !is_cecprobe)
        return usage();
    unsigned long gaddr = 0, greg = 0, gcount = 1;
    int iarg[3] = {0, 0, 0}; /* checked numeric arguments (volume, cpadjust) */
    static uint8_t edid[256];
    if (is_glreset || is_glinit || is_glvol || is_txinit || is_txunmute || is_txformat || is_txcsc || is_txup || is_txaudio || is_codecinit || is_audiomux) {
        if (nargs != 1 || strcmp(args[0], "--send") != 0) return usage();
    } else if (is_volume) {
        if (nargs != 3 || strcmp(args[2], "--send") != 0 || parse_int(args[0], 0, 100, &iarg[0]) != 0 ||
            parse_int(args[1], 0, 100, &iarg[1]) != 0) {
            fprintf(stderr, "volume: CAPTURE and PASSTHROUGH must be whole numbers 0..100\n");
            return usage();
        }
    } else if (is_cpadjust) {
        if (nargs != 4 || strcmp(args[3], "--send") != 0 || parse_int(args[0], -128, 127, &iarg[0]) != 0 ||
            parse_int(args[1], 0, 255, &iarg[1]) != 0 || parse_int(args[2], 0, 255, &iarg[2]) != 0) {
            fprintf(stderr, "cpadjust: BRIGHTNESS -128..127, CONTRAST and SATURATION 0..255 (whole numbers)\n");
            return usage();
        }
    } else if (is_cecprobe) {
        if (nargs != 2 || strcmp(args[1], "--send") != 0 || parse_int(args[0], 1, 600, &iarg[0]) != 0) return usage();
    } else if (is_cecpoll) {
        if (nargs != 1 || strcmp(args[0], "--send") != 0) return usage();
    } else if (is_cecread) {
        if (nargs != 0) return usage();
    } else if (is_ceclisten) {
        if (nargs != 2 || strcmp(args[1], "--send") != 0 || parse_int(args[0], 1, 600, &iarg[0]) != 0) return usage();
    } else if (is_ledread) {
        if (nargs != 0) return usage();
    } else if (is_led) {
        iarg[0] = 100; /* brightness (batch L3) */
        int ok = rs_led_from_name(args[0]) >= 0 &&
                 ((nargs == 2 && strcmp(args[1], "--send") == 0) ||
                  (nargs == 4 && strcmp(args[1], "--brightness") == 0 && parse_int(args[2], 0, 100, &iarg[0]) == 0 &&
                   strcmp(args[3], "--send") == 0));
        if (nargs < 1 || !ok) {
            fprintf(stderr, "presets:");
            for (int k = 0; k < RS_LED_COUNT; k++) fprintf(stderr, " %s", rs_led_name((rs_led_preset)k));
            fprintf(stderr, "\n");
            return usage();
        }
    } else if (is_ledtour || is_leddim) {
        char *e = NULL;
        if (nargs != 2 || strcmp(args[1], "--send") != 0) return usage();
        gcount = strtoul(args[0], &e, 10);
        if (*e || gcount == 0 || gcount > 60) return usage();
    } else if (is_glset) {
        char *e1 = NULL, *e2 = NULL;
        if (nargs != 3 || strcmp(args[2], "--send") != 0) return usage();
        greg = strtoul(args[0], &e1, 16);
        gaddr = strtoul(args[1], &e2, 16); /* value */
        if (*e1 || *e2 || greg > 0x7F || gaddr > 0xFF) return usage();
    } else if (is_up) {
        if (nargs > 1) return usage();
        int er = RS_OK;
        if (nargs == 1 && strcmp(args[0], "rework") == 0) rs_edid_rework_build(edid);
        else er = rs_edid_load(nargs == 1 ? args[0] : "re/extracted/edid_0x56e00.bin", edid);
        if (er != RS_OK) { fprintf(stderr, "EDID file missing or not a pinned EDID (%s)\n", rs_status_name(er)); return 1; }
    } else if (is_txwatch) {
        char *e = NULL;
        if (nargs != 1) return usage();
        gcount = strtoul(args[0], &e, 10);
        if (*e || gcount == 0 || gcount > 86400) return usage();
    } else if (is_afmt) {
        if (nargs != 1 || strcmp(args[0], "--send") != 0) return usage();
    } else if (is_run) {
        char *e = NULL;
        if (nargs < 1 || nargs > 2) return usage();
        gcount = strtoul(args[0], &e, 10);
        if (*e || gcount == 0 || gcount > 3600) return usage();
    } else if (is_live) {
        char *e = NULL;
        if (nargs != 3 || strcmp(args[0], "--send") != 0) return usage();
        gcount = strtoul(args[2], &e, 10);
        if (*e || gcount == 0 || gcount > 1024) return usage();
    } else if (is_capture) {
        char *e = NULL;
        if (nargs != 2) return usage();
        gcount = strtoul(args[1], &e, 10);
        if (*e || gcount == 0 || gcount > 1024) return usage();
    } else if (is_v1 || is_v2) {
        if (nargs != 1 || (strcmp(args[0], "--dry-run") != 0 && strcmp(args[0], "--send") != 0)) return usage();
    } else if (is_stream) {
        if (!((nargs == 1 && strcmp(args[0], "--dry-run") == 0) ||
              ((nargs == 2 || nargs == 3) && strcmp(args[0], "--send") == 0)))
            return usage();
        if (nargs == 3) {
            char *e = NULL;
            gcount = strtoul(args[2], &e, 10);
            if (*e || gcount == 0 || gcount > 1024) return usage();
        } else {
            gcount = 128;
        }
    } else if (is_rxpower) {
        if (nargs != 1 || (strcmp(args[0], "--dry-run") != 0 && strcmp(args[0], "--send") != 0)) return usage();
    } else if (is_edid) {
        if (nargs != 2 || (strcmp(args[0], "--dry-run") != 0 && strcmp(args[0], "--send") != 0)) return usage();
        size_t got = sizeof edid;
        int extra = EOF;
        if (strcmp(args[1], "rework") == 0) rs_edid_rework_build(edid);
        else {
            FILE *ef = fopen(args[1], "rb");
            if (!ef) { perror(args[1]); return 1; }
            got = fread(edid, 1, sizeof edid, ef);
            extra = fgetc(ef);
            fclose(ef);
        }
        char hex[65];
        rs_sha256_hex(edid, got, hex);
        if (got != 256 || extra != EOF || rs_edid_identify(edid, 256) == RS_EDID_UNKNOWN) {
            fprintf(stderr, "EDID must be a pinned 256-byte image (Razer %s or rework %s); got %zu bytes, sha256 %s\n",
                    RS_RIPSAW_EDID_SHA256, RS_REWORK_EDID_SHA256, got, hex);
            return 1;
        }
    } else if (is_dump) {
        char *e1 = NULL, *e2 = NULL, *e3 = NULL;
        if (nargs != 3) return usage();
        gaddr = strtoul(args[0], &e1, 16);
        greg = strtoul(args[1], &e2, 16);
        gcount = strtoul(args[2], &e3, 16);
        if (*e1 || *e2 || *e3 || gaddr > 0xff || greg > 0xff || gcount == 0 || greg + gcount > 0x100)
            return usage();
    } else if (is_get) {
        char *e1 = NULL, *e2 = NULL;
        if (nargs != 2) return usage();
        gaddr = strtoul(args[0], &e1, 16);
        greg = strtoul(args[1], &e2, 16);
        if (*e1 || *e2 || gaddr > 0xff || greg > 0xff) return usage();
    } else if (nargs) return usage();

    char defpath[256];
    if (!tpath) {
        time_t now = time(NULL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        char stamp[32];
        strftime(stamp, sizeof stamp, "%Y-%m-%d-%H%M%S", &tmv);
        snprintf(defpath, sizeof defpath, "captures/transcripts/%s-%s.txt", stamp, cmd);
        tpath = defpath;
    }
    FILE *log = rs_plat_fopen(tpath, "a");
    if (!log) { perror(tpath); return 1; }
    fprintf(log, "# ripsawctl %s\n", cmd);

    rs_usb_info info;
    memset(&info, 0, sizeof info);
    int st = 0;
    const char *detail = "";
    rs_transport *t = rs_usb_open(log, &info, &st, &detail);
    if (!t) {
        fprintf(stderr, "open/claim failed: %s (%s)\n", rs_status_name(st), detail);
        fprintf(log, "# open/claim failed: %s (%s)\n", rs_status_name(st), detail);
        fclose(log);
        return 1;
    }
    printf("Razer Ripsaw 1532:0D00  serial %s  bcdDevice 0x%04x  bus %u addr %u\n",
           info.serial[0] ? info.serial : "?", info.bcd_device, info.bus, info.address);
    printf("link: %s%s\n", speed_name(info.speed),
           info.speed == LIBUSB_SPEED_SUPER || info.speed == LIBUSB_SPEED_SUPER_PLUS ? "" : "  << WARNING: not SuperSpeed");
    printf("interface 0: claimed OK\n");

    int rc = 0;
    if (strcmp(cmd, "probe") == 0) {
        uint8_t v = 0;
        int r = rs_fpga_read_version(t, &v);
        if (r == RS_OK) printf("FPGA version (I2C 0x20 reg 0x00): 0x%02X\n", v);
        else { printf("FPGA version read failed: %s\n", rs_status_name(r)); rc = 1; }
        if (rc == 0) {
            uint8_t id = 0;
            r = rs_adv7604_read_id(t, &id);
            if (r == RS_OK)
                printf("ADV7604 IO reg 0xFB: 0x%02X (%s)\n", id,
                       id == 0x68 ? "matches ADV7604 reset default" : "UNEXPECTED, expected 0x68");
            else { printf("ADV7604 id read failed: %s\n", rs_status_name(r)); rc = 1; }
        }
    }
    if (is_release) {
        int r = rs_release_receiver_reset(t);
        printf("release ADV7604 reset (PCA9539A port 0 := 0x33, 0x32): %s\n", rs_status_name(r));
        if (r == RS_OK) {
            uint8_t id = 0;
            r = rs_adv7604_read_id(t, &id);
            if (r == RS_OK)
                printf("ADV7604 IO reg 0xFB: 0x%02X (%s)\n", id,
                       id == 0x68 ? "matches ADV7604 reset default" : "UNEXPECTED, expected 0x68");
            else printf("ADV7604 id read: %s\n", rs_status_name(r));
        }
        if (r != RS_OK) rc = 1;
    }
    if (is_rxreset) {
        int r = rs_pulse_receiver_reset(t);
        printf("ADV7604 reset pulse (PCA9539A port 0 := 0x72, 0x32, 0x72): %s\n", rs_status_name(r));
        if (r == RS_OK) {
            struct timespec ts = {0, 50 * 1000000L};
            nanosleep(&ts, NULL);
            uint8_t id = 0;
            r = rs_adv7604_read_id(t, &id);
            if (r == RS_OK)
                printf("ADV7604 IO reg 0xFB: 0x%02X (%s)\n", id,
                       id == 0x68 ? "matches ADV7604 reset default" : "UNEXPECTED, expected 0x68");
            else printf("ADV7604 id read: %s\n", rs_status_name(r));
        }
        if (r != RS_OK) rc = 1;
    }
    if (is_rxstatus) {
        rs_rx_status rx;
        int r = rs_rx_read_status(t, &rx);
        if (r != RS_OK) { printf("rxstatus: %s\n", rs_status_name(r)); rc = 1; }
        else {
            printf("IO 0x0C = 0x%02X  power: %s\n", rx.io_0c, (rx.io_0c & 0x24) ? "chip or CP powered down" : "on");
            printf("IO 0x6A = 0x%02X  TMDS clock port A: %s, TMDS lock: %s, bit0: %s\n", rx.io_6a,
                   (rx.io_6a & 0x10) ? "detected" : "none", (rx.io_6a & 0xE0) == 0xE0 ? "locked" : "not locked",
                   (rx.io_6a & 0x01) ? "HDMI" : "DVI");
            printf("IO 0x6F = 0x%02X  cable/5V detect port A: %s\n", rx.io_6f, (rx.io_6f & 0x10) ? "yes" : "no");
            printf("IO 0x60 = 0x%02X\n", rx.io_60);
            printf("HDMI 0x05 = 0x%02X  HDMI mode: %s\n", rx.hdmi_05, (rx.hdmi_05 & 0x80) ? "HDMI" : "DVI/none");
            unsigned w = ((unsigned)rx.hdmi_07 << 8 | rx.hdmi_08) & 0xFFFu;
            unsigned h = ((unsigned)rx.hdmi_09 << 8 | rx.hdmi_0a) & 0xFFFu;
            printf("HDMI 0x07..0x0A = %02X %02X %02X %02X  active %u x %u (field 0)\n", rx.hdmi_07, rx.hdmi_08,
                   rx.hdmi_09, rx.hdmi_0a, w, h);
            printf("IO 0xF3..0xFE (sub-map addresses) =");
            for (int k = 0; k < 12; k++) printf(" %02X", rx.io_map_addr[k]);
            printf("\n");
        }
    }
    if (is_up) {
        rs_bringup_report rep;
        int r = rs_bringup(t, edid, up_log, NULL, &rep);
        printf("up: %s (video steps %d, audio steps %d, pass-through %s%s)\n", rs_status_name(r), rep.video_steps,
               rep.audio_steps, rep.tx_up ? "brought up" : "unchanged", rep.tx_hdmi_audio ? ", HDMI audio on" : "");
        if (r != RS_OK) rc = 1;
    }
    if (is_audiomux) {
        uint8_t out0 = 0, cfg0 = 0xFF, after = 0;
        int r = rs_i2c_read8(t, 0xE8, 0x02, &out0);
        if (r == RS_OK) r = rs_i2c_read8(t, 0xE8, 0x06, &cfg0);
        if (r != RS_OK || out0 != 0x72 || cfg0 != 0x00) {
            printf("guard failed (P0 out 0x%02X, config 0x%02X, %s). Nothing sent.\n", out0, cfg0, rs_status_name(r));
            rc = 1;
        } else {
            static const uint8_t pkt[5] = {0x01, 0x74, 0x01, 0x02, 0x71};
            size_t got = 0;
            r = t->bulk_out(t, 0x01, pkt, sizeof pkt, &got, 1000);
            if (r == RS_OK) r = rs_i2c_read8(t, 0xE8, 0x02, &after);
            printf("M1 (P0 0x72 -> 0x71, HDMI audio): %s, P0 now 0x%02X\n", rs_status_name(r), after);
            if (r != RS_OK) rc = 1;
        }
    }
    if (is_codecinit) {
        uint8_t out0 = 0, r3 = 0;
        int r = rs_i2c_read8(t, 0xE8, 0x02, &out0);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x30, 0x03, &r3);
        if (r != RS_OK || out0 != 0x72 || r3 != 0x10) {
            printf("guard failed (PCA out0 0x%02X, codec reg 3 0x%02X, %s). Nothing sent.\n", out0, r3, rs_status_name(r));
            rc = 1;
        } else {
            static const uint8_t cw[][2] = {{0x03, 0x91}, {0x04, 0x10}, {0x05, 0x00}, {0x06, 0x00}, {0x0B, 0x01}, {0x08, 0xC0},
                                            {0x09, 0x30}, {0x0C, 0x00}, {0x15, 0x78}, {0x18, 0x78}, {0x0F, 0x0D}, {0x16, 0x1C},
                                            {0x10, 0x0D}, {0x13, 0x1C}, {0x0F, 0x0D}, {0x10, 0x0D}};
            static rs_batch b;
            memset(&b, 0, sizeof b);
            static const uint8_t pin[3] = {0x72, 0x52, 0x72};
            for (int k = 0; k < 3; k++) {
                rs_step *sp = &b.step[b.n++];
                sp->kind = RS_STEP_WRITE; sp->pkt[0] = 0x01; sp->pkt[1] = 0x74; sp->pkt[2] = 0x01; sp->pkt[3] = 0x02; sp->pkt[4] = pin[k]; sp->len = 5;
                rs_step *w = &b.step[b.n++]; w->kind = RS_STEP_SLEEP; w->ms = 10;
            }
            for (size_t k = 0; k < sizeof cw / sizeof cw[0]; k++) {
                rs_step *sp = &b.step[b.n++];
                sp->kind = RS_STEP_WRITE; sp->pkt[0] = 0x01; sp->pkt[1] = 0x18; sp->pkt[2] = 0x01; sp->pkt[3] = cw[k][0]; sp->pkt[4] = cw[k][1]; sp->len = 5;
            }
            size_t failed = 0;
            r = rs_run_batch(t, &b, &failed);
            if (r != RS_OK) { printf("C1 STOPPED at step %zu: %s\n", failed, rs_status_name(r)); rc = 1; }
            else printf("C1 sent: reset pulse + %zu codec writes OK\n", sizeof cw / sizeof cw[0]);
        }
    }
    if (is_volume) {
        static const uint8_t vr2[4] = {0x47, 0x48, 0x4F, 0x50}, vr1[4] = {0x45, 0x46, 0x4D, 0x4E};
        const uint8_t *vr = is_auxvol ? vr1 : vr2;
        uint8_t before[4] = {0}, after[4] = {0}, out1 = 0;
        int r = rs_i2c_read8(t, 0xE8, 0x03, &out1);
        if (r == RS_OK && out1 != 0xCF) { printf("guard: PCA port 1 = 0x%02X, not 0xCF (mixer in reset?). Nothing sent.\n", out1); rc = 1; }
        for (int k = 0; k < 4 && r == RS_OK && rc == 0; k++) r = rs_i2c_read8(t, 0x94, vr[k], &before[k]);
        if (r == RS_OK && rc == 0)
            r = is_auxvol ? rs_mixer_set_aux_volume(t, iarg[0], iarg[1]) : rs_mixer_set_volume(t, iarg[0], iarg[1]);
        for (int k = 0; k < 4 && r == RS_OK && rc == 0; k++) r = rs_i2c_read8(t, 0x94, vr[k], &after[k]);
        if (rc == 0) printf("%s mixer %02X %02X %02X %02X: %02X %02X %02X %02X -> %02X %02X %02X %02X (%s)\n", is_auxvol ? "V1 aux" : "V2 console",
                            vr[0], vr[1], vr[2], vr[3], before[0], before[1], before[2],
                            before[3], after[0], after[1], after[2], after[3], rs_status_name(r));
        if (r != RS_OK) rc = 1;
    }
    if (is_cpadjust) {
        int b = iarg[0], c = iarg[1], sa = iarg[2];
        uint8_t before[5] = {0}, after[5] = {0};
        int r = RS_OK;
        for (int k = 0; k < 5 && r == RS_OK; k++) r = rs_i2c_read8(t, 0x44, (uint8_t)(0x3A + k), &before[k]);
        if (r == RS_OK) r = rs_rx_cp_adjust(t, b, c, sa);
        for (int k = 0; k < 5 && r == RS_OK; k++) r = rs_i2c_read8(t, 0x44, (uint8_t)(0x3A + k), &after[k]);
        printf("S1 CP 0x3A..0x3E: %02X %02X %02X %02X %02X -> %02X %02X %02X %02X %02X (%s)\n", before[0], before[1], before[2],
               before[3], before[4], after[0], after[1], after[2], after[3], after[4], rs_status_name(r));
        if (r != RS_OK) rc = 1;
    }
    if (is_cecread || is_ceclisten) rc = cec_cmd(t, is_ceclisten ? iarg[0] : 0);
    if (is_cecpoll) rc = cec_poll(t);
    if (is_cecprobe) rc = cec_probe(t, iarg[0]);
    if (is_ledread || is_led || is_ledtour || is_leddim) {
        uint8_t ver = 0, regs[10] = {0};
        int r = rs_fpga_read_version(t, &ver);
        if (r != RS_OK) { printf("guard: FPGA version read failed (%s). Nothing sent.\n", rs_status_name(r)); rc = 1; }
        else {
            r = rs_led_read(t, regs);
            printf("FPGA version 0x%02X; LED regs 0x80..0x89 (%s):", ver, rs_status_name(r));
            for (int k = 0; k < 10; k++) printf(" %02X", regs[k]);
            printf("\n");
            if (r != RS_OK) rc = 1;
        }
        if (rc == 0 && (is_led || is_ledtour || is_leddim)) {
            r = rs_led_init(t);
            printf("L2 init (0x87 := 3, 0x89 := 3): %s\n", rs_status_name(r));
            if (r != RS_OK) rc = 1;
        }
        if (rc == 0 && is_led) {
            int p = rs_led_from_name(args[0]);
            r = rs_led_apply_level(t, (rs_led_preset)p, (unsigned)iarg[0]);
            printf("L2 preset %s at %d %% brightness (L3): %s\n", args[0], iarg[0], rs_status_name(r));
            if (r != RS_OK) rc = 1;
        }
        if (rc == 0 && is_leddim) {
            /* L3 step 1 (docs/batches/L3-led-brightness.md): channel 2 (green) steady, level 0x81 only from the
             * driver's own values (L2 pairs); ends at 30 % so the user can look at it */
            static const uint8_t level[] = {0x64, 0x1E, 0x64, 0x46, 0x64, 0x1E};
            for (size_t k = 0; k < sizeof level && rc == 0; k++) {
                r = rs_i2c_write8(t, RS_FPGA_I2C_ADDR, 0x80, 0x21);
                if (r == RS_OK) r = rs_i2c_write8(t, RS_FPGA_I2C_ADDR, 0x81, level[k]);
                if (r == RS_OK) r = rs_i2c_write8(t, RS_FPGA_I2C_ADDR, 0x86, 0x11);
                printf("[%zu/%zu] green steady %u %%: %s\n", k + 1, sizeof level, (unsigned)level[k], rs_status_name(r));
                fflush(stdout);
                if (r != RS_OK) { rc = 1; break; }
                if (k + 1 < sizeof level) { struct timespec ts = {(time_t)gcount, 0}; nanosleep(&ts, NULL); }
            }
        }
        if (rc == 0 && is_ledtour) {
            static const rs_led_preset order[] = {RS_LED_C1, RS_LED_C2, RS_LED_BOTH, RS_LED_OFF, RS_LED_C2_SLOW,
                                                  RS_LED_C1_BREATHE, RS_LED_C2_BREATHE, RS_LED_ALT};
            for (size_t k = 0; k < sizeof order / sizeof order[0] && rc == 0; k++) {
                r = rs_led_apply(t, order[k]);
                printf("[%zu/%zu] preset %s: %s\n", k + 1, sizeof order / sizeof order[0], rs_led_name(order[k]), rs_status_name(r));
                fflush(stdout);
                if (r != RS_OK) { rc = 1; break; }
                struct timespec ts = {(time_t)gcount, 0};
                nanosleep(&ts, NULL);
            }
            if (rc == 0) {
                r = rs_led_read(t, regs);
                printf("after tour, LED regs:");
                for (int k = 0; k < 10; k++) printf(" %02X", regs[k]);
                printf(" (%s)\n", rs_status_name(r));
            }
        }
    }
    if (is_glset) {
        uint8_t before = 0, after = 0;
        int r = rs_i2c_read8(t, 0x94, (uint8_t)greg, &before);
        if (r == RS_OK) {
            const uint8_t pkt[5] = {0x01, 0x4A, 0x01, (uint8_t)greg, (uint8_t)gaddr};
            size_t got = 0;
            r = t->bulk_out(t, 0x01, pkt, sizeof pkt, &got, 1000);
            if (r == RS_OK) r = rs_i2c_read8(t, 0x94, (uint8_t)greg, &after);
        }
        printf("GL730 reg 0x%02lX: 0x%02X -> write 0x%02lX: %s, now 0x%02X\n", greg, before, gaddr, rs_status_name(r), after);
        if (r != RS_OK) rc = 1;
    }
    if (is_txaudio) {
        static const uint8_t gr[6] = {0x41, 0x42, 0xAF, 0x0B, 0x0C, 0x44}, want[6] = {0x10, 0x70, 0x04, 0x0E, 0xC0, 0x01};
        uint8_t v[6] = {0};
        int r = RS_OK, ok = 1;
        for (int k = 0; k < 6 && r == RS_OK; k++) { r = rs_i2c_read8(t, 0x7A, gr[k], &v[k]); if (v[k] != want[k]) ok = 0; }
        if (r != RS_OK || !ok) {
            printf("guard failed (41 %02X 42 %02X AF %02X 0B %02X 0C %02X 44 %02X, %s). Nothing sent.\n", v[0], v[1], v[2], v[3], v[4], v[5], rs_status_name(r));
            rc = 1;
        } else {
            static const uint8_t pk[6][2] = {{0xAF, 0x06}, {0x0B, 0x8E}, {0x0C, 0xC4}, {0x44, 0x09}, {0x44, 0x49}, {0x44, 0x69}};
            static rs_batch b;
            memset(&b, 0, sizeof b);
            for (int k = 0; k < 6; k++) {
                rs_step *sp = &b.step[b.n++];
                sp->kind = RS_STEP_WRITE; sp->pkt[0] = 0x01; sp->pkt[1] = 0x3D; sp->pkt[2] = 0x01;
                sp->pkt[3] = pk[k][0]; sp->pkt[4] = pk[k][1]; sp->len = 5;
            }
            size_t failed = 0;
            r = rs_run_batch(t, &b, &failed);
            if (r != RS_OK) { printf("T5 STOPPED at write %zu: %s\n", failed, rs_status_name(r)); rc = 1; }
            else printf("T5 sent: all 6 writes OK\n");
        }
    }
    if (is_txup) {
        rs_tx_status st0;
        int r = rs_tx_read_status(t, &st0);
        if (r != RS_OK) { printf("status read failed: %s\n", rs_status_name(r)); rc = 1; }
        else if (!rs_tx_hpd(&st0)) printf("no monitor on HDMI OUT (0x42 = 0x%02X): nothing to do\n", st0.status);
        else {
            int need_audio = 0;
            if (!rs_tx_powered_down(&st0)) {
                uint8_t af = 0;
                r = rs_i2c_read8(t, 0x7A, 0xAF, &af);
                need_audio = r == RS_OK && !(af & 0x02);
                printf("pass-through already up (0x41 = 0x%02X, %s mode)\n", st0.power, (af & 0x02) ? "HDMI" : "DVI");
            } else {
                size_t failed = 0;
                r = rs_tx_bringup(t, &failed);
                if (r == RS_OK) { printf("pass-through up: T1 -> T2 -> T3 sent (%zu writes)\n", rs_tx_bringup_len()); need_audio = 1; }
                else { printf("pass-through bring-up STOPPED (write %zu): %s\n", failed, rs_status_name(r)); rc = 1; }
            }
            if (need_audio) {
                int en = 0;
                r = rs_tx_enable_hdmi_audio(t, &en);
                if (r != RS_OK) { printf("pass-through audio step failed: %s\n", rs_status_name(r)); rc = 1; }
                else printf("pass-through audio: %s\n", en ? "HDMI mode + audio on (T5)" : "sink is DVI-only or EDID not ready: stays DVI");
            }
        }
    }
    if (is_txwatch) {
        signal(SIGINT, on_sigint);
        rs_tx_watch w = {0};
        uint64_t end = rs_monotonic_ns() + (uint64_t)gcount * 1000000000ull;
        printf("watching the pass-through for %lu s (Ctrl-C stops)\n", gcount);
        g_stop = 0;
        while (!g_stop && rs_monotonic_ns() < end) {
            int did = 0, r = rs_tx_poll(t, &w, &did);
            if (did) { printf("monitor reconnected: transmitter re-init %s\n", rs_status_name(r)); fflush(stdout); }
            else if (r != RS_OK) { printf("status read failed: %s\n", rs_status_name(r)); rc = 1; break; }
            struct timespec sl = {1, 0};
            nanosleep(&sl, NULL);
        }
        printf("txwatch: %u polls, %u re-inits, %u failed\n", w.polls, w.reinits, w.failures);
    }
    if (is_txcsc) {
        uint8_t id1 = 0, id2 = 0, pwr = 0, hi = 0;
        int r = rs_i2c_read8(t, 0x7A, 0xF5, &id1);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x7A, 0xF6, &id2);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x7A, 0x41, &pwr);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x7A, 0x1E, &hi);
        if (r != RS_OK || id1 != 0x75 || id2 != 0x11 || (pwr & 0x40) || hi != 0x1C) {
            printf("guard failed (id %02X %02X, 0x41 0x%02X, 0x1E 0x%02X, %s). Nothing sent.\n", id1, id2, pwr, hi, rs_status_name(r));
            rc = 1;
        } else {
            static const uint8_t pk[2][5] = {{0x01, 0x3D, 0x01, 0x1E, 0x1A}, {0x01, 0x3D, 0x01, 0x1F, 0x84}};
            static rs_batch b;
            memset(&b, 0, sizeof b);
            for (int k = 0; k < 2; k++) { b.step[k].kind = RS_STEP_WRITE; memcpy(b.step[k].pkt, pk[k], 5); b.step[k].len = 5; }
            b.n = 2;
            size_t failed = 0;
            r = rs_run_batch(t, &b, &failed);
            if (r != RS_OK) { printf("T4 STOPPED at write %zu: %s\n", failed, rs_status_name(r)); rc = 1; }
            else printf("T4 sent: both writes OK\n");
        }
    }
    if (is_txformat) {
        uint8_t id1 = 0, id2 = 0, pwr = 0, r15 = 0;
        int r = rs_i2c_read8(t, 0x7A, 0xF5, &id1);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x7A, 0xF6, &id2);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x7A, 0x41, &pwr);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x7A, 0x15, &r15);
        if (r != RS_OK || id1 != 0x75 || id2 != 0x11 || (pwr & 0x40) || r15 != 0x20) {
            printf("guard failed (id %02X %02X, 0x41 0x%02X, 0x15 0x%02X, %s). Nothing sent.\n", id1, id2, pwr, r15, rs_status_name(r));
            rc = 1;
        } else {
            static const uint8_t pk[3][5] = {{0x01, 0x3D, 0x01, 0x15, 0x21}, {0x01, 0x3D, 0x01, 0x16, 0x30},
                                             {0x01, 0x3D, 0x01, 0x48, 0x00}};
            static rs_batch b;
            memset(&b, 0, sizeof b);
            for (int k = 0; k < 3; k++) { b.step[k].kind = RS_STEP_WRITE; memcpy(b.step[k].pkt, pk[k], 5); b.step[k].len = 5; }
            b.n = 3;
            size_t failed = 0;
            r = rs_run_batch(t, &b, &failed);
            if (r != RS_OK) { printf("T3 STOPPED at write %zu: %s\n", failed, rs_status_name(r)); rc = 1; }
            else printf("T3 sent: all 3 writes OK\n");
        }
    }
    if (is_txunmute) {
        uint8_t id1 = 0, id2 = 0, pwr = 0, d5 = 0;
        int r = rs_i2c_read8(t, 0x7A, 0xF5, &id1);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x7A, 0xF6, &id2);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x7A, 0x41, &pwr);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x7A, 0xD5, &d5);
        if (r != RS_OK || id1 != 0x75 || id2 != 0x11 || (pwr & 0x40) || d5 != 0x01) {
            printf("guard failed (id %02X %02X, 0x41 0x%02X, 0xD5 0x%02X, %s). Nothing sent.\n", id1, id2, pwr, d5, rs_status_name(r));
            rc = 1;
        } else {
            static const uint8_t pkt[5] = {0x01, 0x3D, 0x01, 0xD5, 0x00};
            static rs_batch b;
            memset(&b, 0, sizeof b);
            b.step[0].kind = RS_STEP_WRITE; memcpy(b.step[0].pkt, pkt, 5); b.step[0].len = 5; b.n = 1;
            size_t failed = 0;
            r = rs_run_batch(t, &b, &failed);
            printf("T2 (0xD5 := 0x00): %s\n", rs_status_name(r));
            if (r != RS_OK) rc = 1;
        }
    }
    if (is_txinit) {
        uint8_t id1 = 0, id2 = 0, pwr = 0;
        int r = rs_i2c_read8(t, 0x7A, 0xF5, &id1);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x7A, 0xF6, &id2);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x7A, 0x41, &pwr);
        if (r != RS_OK || id1 != 0x75 || id2 != 0x11 || !(pwr & 0x40)) {
            printf("guard failed (chip id %02X %02X, reg 0x41 0x%02X, %s). Nothing sent.\n", id1, id2, pwr, rs_status_name(r));
            rc = 1;
        } else {
            static rs_batch b;
            memset(&b, 0, sizeof b);
            for (size_t k = 0; k < RS_BATCH_T1_COUNT && b.n < RS_BATCH_MAX; k++) {
                rs_step *sp = &b.step[b.n++];
                sp->kind = RS_STEP_WRITE;
                sp->pkt[0] = 0x01; sp->pkt[1] = 0x3D; sp->pkt[2] = 0x01;
                sp->pkt[3] = RS_BATCH_T1[k][0]; sp->pkt[4] = RS_BATCH_T1[k][1];
                sp->len = 5;
            }
            size_t failed = 0;
            r = b.n == RS_BATCH_T1_COUNT ? rs_run_batch(t, &b, &failed) : RS_ERR_ARG;
            if (r != RS_OK) { printf("T1 STOPPED at write %zu: %s. Nothing further sent.\n", failed, rs_status_name(r)); rc = 1; }
            else printf("T1 sent: all %zu writes OK\n", b.n);
        }
    }
    if (is_glvol) {
        uint8_t out1 = 0, probe = 0;
        int r = rs_i2c_read8(t, 0xE8, 0x03, &out1);
        int pr = r == RS_OK ? rs_i2c_read8(t, 0x94, 0x00, &probe) : r;
        if (r != RS_OK || out1 != 0xCF || pr != RS_OK) {
            printf("guard failed (output P1 0x%02X, GL730 %s). Nothing sent.\n", out1, rs_status_name(pr));
            rc = 1;
        } else {
            static rs_batch b;
            memset(&b, 0, sizeof b);
            for (size_t k = 0; k < RS_BATCH_G3_COUNT; k++) {
                rs_step *sp = &b.step[b.n++];
                sp->kind = RS_STEP_WRITE;
                sp->pkt[0] = 0x01; sp->pkt[1] = 0x4A; sp->pkt[2] = 0x01;
                sp->pkt[3] = RS_BATCH_G3[k][0]; sp->pkt[4] = RS_BATCH_G3[k][1];
                sp->len = 5;
            }
            size_t failed = 0;
            r = rs_run_batch(t, &b, &failed);
            if (r != RS_OK) { printf("G3 STOPPED at write %zu: %s. Nothing further sent.\n", failed, rs_status_name(r)); rc = 1; }
            else printf("G3 sent: all %zu writes OK\n", b.n);
        }
    }
    if (is_glinit) {
        uint8_t out1 = 0, probe = 0;
        int r = rs_i2c_read8(t, 0xE8, 0x03, &out1);
        int pr = r == RS_OK ? rs_i2c_read8(t, 0x94, 0x00, &probe) : r;
        if (r != RS_OK || out1 != 0xCF || pr != RS_OK) {
            printf("guard failed (output P1 0x%02X, GL730 %s). Nothing sent.\n", out1, rs_status_name(pr));
            rc = 1;
        } else {
            static rs_batch b;
            memset(&b, 0, sizeof b);
            for (size_t k = 0; k < RS_BATCH_G2_COUNT && b.n < RS_BATCH_MAX; k++) {
                rs_step *sp = &b.step[b.n++];
                sp->kind = RS_STEP_WRITE;
                sp->pkt[0] = 0x01; sp->pkt[1] = 0x4A; sp->pkt[2] = 0x01;
                sp->pkt[3] = RS_BATCH_G2[k][0]; sp->pkt[4] = RS_BATCH_G2[k][1];
                sp->len = 5;
            }
            size_t failed = 0;
            r = b.n == RS_BATCH_G2_COUNT ? rs_run_batch(t, &b, &failed) : RS_ERR_ARG;
            if (r != RS_OK) { printf("G2 STOPPED at write %zu: %s. Nothing further sent.\n", failed, rs_status_name(r)); rc = 1; }
            else printf("G2 sent: all %zu writes OK\n", b.n);
        }
    }
    if (is_glreset) {
        uint8_t out1 = 0, cfg1 = 0, after = 0, probe = 0;
        int r = rs_i2c_read8(t, 0xE8, 0x03, &out1);
        if (r == RS_OK) r = rs_i2c_read8(t, 0xE8, 0x07, &cfg1);
        if (r != RS_OK || out1 != 0x4F || cfg1 != 0x09) {
            printf("guard failed (output P1 0x%02X, config P1 0x%02X, %s). Nothing sent.\n", out1, cfg1, rs_status_name(r));
            rc = 1;
        } else {
            static rs_batch b;
            static const uint8_t hi[5] = {0x01, 0x74, 0x01, 0x03, 0xCF}, lo[5] = {0x01, 0x74, 0x01, 0x03, 0x4F};
            const uint8_t *seq[3] = {hi, lo, hi};
            memset(&b, 0, sizeof b);
            for (int k = 0; k < 3; k++) {
                rs_step *sp = &b.step[b.n++];
                sp->kind = RS_STEP_WRITE;
                memcpy(sp->pkt, seq[k], 5);
                sp->len = 5;
                sp->note = k == 1 ? "GL730 reset: pin 1.7 := 0" : "pin 1.7 := 1";
                if (k < 2) { rs_step *w = &b.step[b.n++]; w->kind = RS_STEP_SLEEP; w->ms = 5; w->note = "5 ms"; }
            }
            size_t failed = 0;
            r = rs_run_batch(t, &b, &failed);
            if (r == RS_OK) r = rs_i2c_read8(t, 0xE8, 0x03, &after);
            printf("GL730 reset pulse (pin 1.7: 1, 0, 1): %s; output P1 now 0x%02X\n", rs_status_name(r), after);
            if (r == RS_OK) {
                struct timespec qd = {0, 10 * 1000000L};
                nanosleep(&qd, NULL);
                int pr = rs_i2c_read8(t, 0x94, 0x00, &probe);
                printf("GL730 probe, reg 0x00: %s%s\n", rs_status_name(pr), pr == RS_OK ? "" : " (no answer)");
                if (pr == RS_OK) printf("  value 0x%02X\n", probe);
            } else rc = 1;
        }
    }
    if (is_afmt) {
        uint8_t ver = 0, before = 0, after = 0;
        int r = rs_fpga_read_version(t, &ver);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x20, 0x07, &before);
        if (r != RS_OK || ver != 0x64) { printf("guard failed (FPGA version 0x%02X, %s). Nothing sent.\n", ver, rs_status_name(r)); rc = 1; }
        else {
            static const uint8_t afmt[5] = {0x01, 0x10, 0x01, 0x07, 0x0F};
            size_t got = 0;
            r = t->bulk_out(t, 0x01, afmt, sizeof afmt, &got, 1000);
            if (r == RS_OK) r = rs_i2c_read8(t, 0x20, 0x07, &after);
            printf("FPGA reg 0x07: before 0x%02X, write 0x0F: %s, after 0x%02X\n", before, rs_status_name(r), after);
            if (r != RS_OK) rc = 1;
        }
    }
    if (is_run) {
        uint8_t ver = 0, r05 = 0, r06 = 0;
        rs_rx_status rx;
        int r = rs_fpga_read_version(t, &ver);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x20, 0x05, &r05);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x20, 0x06, &r06);
        if (r == RS_OK) r = rs_rx_read_status(t, &rx);
        unsigned w = ((unsigned)rx.hdmi_07 << 8 | rx.hdmi_08) & 0xFFFu, h = ((unsigned)rx.hdmi_09 << 8 | rx.hdmi_0a) & 0xFFFu;
        int locked = (rx.io_6a & 0xE0) == 0xE0;
        static rs_batch b;
        if (r != RS_OK || ver != 0x64 || r05 != 0x00 || r06 != 0x00 || !locked || w != 1920 || h != 1080 || !t->stream_run ||
            rs_build_live_batch(r05, 1, 65536, &b) != 0) {
            printf("guard failed (FPGA 0x%02X/0x%02X/0x%02X, receiver %s %u x %u): run scripts/ripsaw-up.sh first. Nothing sent.\n",
                   ver, r05, r06, locked ? "locked" : "not locked", w, h);
            rc = 1;
        } else {
            /* Batch R: driver-style start (format, flush 0x14, idle, work mode) and stop (idle, flush). */
            static rs_batch start, stop;
            rs_build_run_start(&start);
            rs_build_run_stop(&stop);
            /* Reads must be queued before the FPGA starts sending, or the FX3
             * can overflow and stall: run the start up to idle, start the I/O
             * thread, then send work mode (same approved packets, new timing). */
            rs_batch pre = start, go = start;
            pre.n = 7;                  /* format x3, flush, 100 ms, idle, 100 ms */
            go.step[0] = start.step[7]; /* work mode */
            go.n = 1;
            size_t failed = 0;
            r = rs_run_batch(t, &pre, &failed);
            if (r != RS_OK) { printf("start STOPPED at step %zu: %s\n", failed, rs_status_name(r)); rc = 1; }
            else {
                rs_awake *awake = rs_plat_awake_begin();
                rs_ring *ring = rs_ring_create(8, RS_FRAME_BYTES);
                static rs_assembler a;
                rs_asm_init(&a, ring, RS_FRAME_BYTES, NULL);
                FILE *sidef = NULL;
                const char *sidep = getenv("RS_SIDE_FILE"); /* optional: save side-block (audio) bytes */
                if (sidep && (sidef = fopen(sidep, "wb"))) { a.side_cb = side_to_file; a.side_ctx = sidef; }
                io_ctx x = {t, &a, RS_OK, 0, 0, 0, 0};
                signal(SIGINT, on_sigint);
                g_stop = 0;
                pthread_t th;
                pthread_create(&th, NULL, io_thread, &x);
                struct timespec qd = {0, 50 * 1000000L};
                nanosleep(&qd, NULL); /* let the I/O thread queue its transfers */
                r = rs_run_batch(t, &go, &failed);
                if (r != RS_OK) { printf("work mode write failed: %s\n", rs_status_name(r)); g_stop = 1; }
                uint8_t *frame = malloc(RS_FRAME_BYTES);
                rs_frame_info fi;
                uint64_t t0 = rs_monotonic_ns(), next = t0 + 1000000000ull, end = t0 + (uint64_t)gcount * 1000000000ull;
                uint64_t popped = 0, id_gaps = 0, last_pop = 0, sec_frames = 0, max_gap_ns = 0, last_t = 0;
                int have_id = 0;
                uint8_t last_id = 0;
                size_t last_bytes = 0;
                FILE *ff = NULL;
                printf(" sec  fps   MB/s  ok_total incomplete bad_trl trunc  ring_drop id_gaps usb_to usb_err\n");
                rs_tx_watch txw = {0};
                const char *twe = getenv("RS_TX_WATCH");
                int tx_watch_on = !(twe && strcmp(twe, "0") == 0);
                while (!g_stop) {
                    if (rs_ring_pop(ring, frame, RS_FRAME_BYTES, &fi, 100)) {
                        popped++;
                        sec_frames++;
                        if (have_id && rs_frame_id_gap(last_id, fi.id) != 0) {
                            id_gaps += rs_frame_id_gap(last_id, fi.id);
                            if (getenv("RS_ID_DEBUG")) printf("      id jump 0x%02X -> 0x%02X\n", last_id, fi.id);
                        }
                        if (last_t && fi.t_ns - last_t > max_gap_ns) max_gap_ns = fi.t_ns - last_t;
                        last_t = fi.t_ns;
                        last_id = fi.id;
                        have_id = 1;
                        if (nargs == 2 && popped == 30 && (ff = fopen(args[1], "wb"))) { fwrite(frame, 1, fi.len, ff); fclose(ff); }
                    }
                    uint64_t now = rs_monotonic_ns();
                    if (now >= next) {
                        printf("%4llu %5llu %6.1f %9llu %10llu %7llu %5llu %10llu %7llu %6zu %7zu\n",
                               (unsigned long long)((now - t0) / 1000000000ull), (unsigned long long)sec_frames,
                               (double)(x.bytes - last_bytes) / 1e6, (unsigned long long)a.st.frames_ok,
                               (unsigned long long)a.st.frames_incomplete, (unsigned long long)a.st.frames_bad_trailer,
                               (unsigned long long)a.st.frames_truncated, (unsigned long long)rs_ring_dropped(ring),
                               (unsigned long long)id_gaps, x.xfer_timeout, x.xfer_err);
                        if (a.st.frames_incomplete) printf("      last rejected unit payload: %zu bytes (%.2f lines)\n", a.st.last_bad_fill, (double)a.st.last_bad_fill / 3840.0);
                        fflush(stdout);
                        last_bytes = x.bytes;
                        sec_frames = 0;
                        next += 1000000000ull;
                        if (tx_watch_on) { /* pass-through: re-init after a monitor hot-plug reset */
                            int did = 0, tr = rs_tx_poll(t, &txw, &did);
                            if (did) printf("      pass-through: monitor reconnected, transmitter re-init (+ HDMI audio if supported) %s\n", rs_status_name(tr));
                        }
                    }
                    if (now >= end) g_stop = 1;
                }
                (void)last_pop;
                pthread_join(th, NULL);
                if (tx_watch_on && txw.reinits + txw.failures) printf("pass-through re-inits: %u ok, %u failed\n", txw.reinits, txw.failures);
                double secs = (double)(rs_monotonic_ns() - t0) / 1e9;
                printf("summary: %.1f s, %llu frames consumed (%.2f fps), %zu bytes (%.1f MB/s), assembler ok %llu incomplete %llu "
                       "bad_trailer %llu truncated %llu oversize %llu, ring drops %llu, frame-id gaps %llu, max frame interval %.1f ms, "
                       "usb: %zu ok %zu timeouts %zu errors, stream end: %s\n",
                       secs, (unsigned long long)popped, (double)popped / secs, x.bytes, (double)x.bytes / secs / 1e6,
                       (unsigned long long)a.st.frames_ok, (unsigned long long)a.st.frames_incomplete,
                       (unsigned long long)a.st.frames_bad_trailer, (unsigned long long)a.st.frames_truncated,
                       (unsigned long long)a.st.frames_oversize, (unsigned long long)rs_ring_dropped(ring),
                       (unsigned long long)id_gaps, (double)max_gap_ns / 1e6, x.xfer_ok, x.xfer_timeout, x.xfer_err,
                       rs_status_name(x.status));
                free(frame);
                rs_ring_destroy(ring);
                if (sidef) { fclose(sidef); printf("side-block bytes: %llu -> %s\n", (unsigned long long)a.st.side_bytes, sidep); }
                if (x.status != RS_ERR_NO_DEVICE) {
                    r = rs_run_batch(t, &stop, &failed);
                    printf("stop (idle + flush 0x14): %s\n", rs_status_name(r));
                } else {
                    printf("device disappeared during capture: nothing more sent\n");
                }
                rs_plat_awake_end(awake);
                if (x.status != RS_OK || popped == 0) rc = 1;
            }
        }
    }
    if (is_live) {
        uint8_t ver = 0, r05 = 0, r06 = 0, r08 = 0;
        rs_rx_status rx;
        int r = rs_fpga_read_version(t, &ver);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x20, 0x05, &r05);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x20, 0x06, &r06);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x20, 0x08, &r08);
        if (r == RS_OK) r = rs_rx_read_status(t, &rx);
        unsigned w = ((unsigned)rx.hdmi_07 << 8 | rx.hdmi_08) & 0xFFFu, h = ((unsigned)rx.hdmi_09 << 8 | rx.hdmi_0a) & 0xFFFu;
        int locked = (rx.io_6a & 0xE0) == 0xE0;
        static rs_batch b;
        if (r != RS_OK) { printf("guard reads failed: %s\n", rs_status_name(r)); rc = 1; }
        else {
            printf("guard state: FPGA 0x%02X SYS_CTL 0x%02X CLR_FMT 0x%02X reg08 0x%02X; receiver %s %u x %u\n", ver, r05, r06,
                   r08, locked ? "locked" : "NOT locked", w, h);
            if (ver != 0x64 || r05 != 0x00 || r06 != 0x00 || !locked || w != 1920 || h != 1080 ||
                rs_build_live_batch(r05, (unsigned)gcount, 65536, &b) != 0) {
                printf("guard failed: expected FPGA 64/00/00 and receiver locked at 1920 x 1080. Nothing sent.\n");
                rc = 1;
            } else {
                printf("SENDING. Batch L, %zu steps:\n", b.n);
                print_batch(&b);
                stream_stats ss;
                memset(&ss, 0, sizeof ss);
                ss.f = fopen(args[1], "wb");
                if (!ss.f) { perror(args[1]); rc = 1; }
                else {
                    size_t failed = 0;
                    r = rs_run_batch_ex(t, &b, &failed, stream_to_file, &ss);
                    fclose(ss.f);
                    if (r != RS_OK) { printf("batch L STOPPED at step %zu: %s\n", failed, rs_status_name(r)); rc = 1; }
                    else printf("batch L sent: all steps OK (idle sent)\n");
                    printf("stream: %zu transfers, %zu OK, %zu timeouts, %zu errors, %zu bytes -> %s\n", ss.calls, ss.ok,
                           ss.timeouts, ss.errors, ss.bytes, args[1]);
                    if (rs_i2c_read8(t, 0x20, 0x08, &r08) == RS_OK) printf("FPGA reg08 after: 0x%02X\n", r08);
                }
            }
        }
    }
    if (is_capture) {
        /* Reads only: no packet is sent to the card. */
        stream_stats ss;
        memset(&ss, 0, sizeof ss);
        ss.f = fopen(args[0], "wb");
        if (!ss.f) { perror(args[0]); rc = 1; }
        else {
            int r = t->stream_in ? t->stream_in(t, 0x83, (unsigned)gcount, 65536, 1000, stream_to_file, &ss) : RS_ERR_ARG;
            fclose(ss.f);
            printf("capture: %s; %zu transfers, %zu OK, %zu timeouts, %zu errors, %zu bytes -> %s\n", rs_status_name(r),
                   ss.calls, ss.ok, ss.timeouts, ss.errors, ss.bytes, args[0]);
            if (r != RS_OK) rc = 1;
        }
    }
    if (is_v1 || is_v2) {
        static rs_batch b;
        uint8_t a0 = 0, a1 = 0, v8a = 0, v0d = 0;
        int r;
        if (is_v1) {
            r = rs_i2c_read8(t, 0xE8, 0x03, &a0);
            if (r == RS_OK) r = rs_i2c_read8(t, 0xE8, 0x07, &a1);
            if (r == RS_OK) printf("guard state: PCA9539A output P1 0x%02X, config P1 0x%02X\n", a0, a1);
            /* V1 guard: the power-on values the approved packets were computed from. */
            if (r == RS_OK && (a0 != 0xCF || a1 != 0x89 || rs_build_v1_batch(a0, a1, &b) != 0)) r = RS_ERR_STATE;
        } else {
            r = rs_i2c_read8(t, 0xE8, 0x02, &a0);
            if (r == RS_OK) r = rs_i2c_read8(t, 0xE8, 0x06, &a1);
            if (r == RS_OK) r = rs_i2c_read8(t, 0x30, 0x8A, &v8a);
            if (r == RS_OK) r = rs_i2c_read8(t, 0x30, 0x0D, &v0d);
            if (r == RS_OK)
                printf("guard state: PCA9539A output P0 0x%02X, config P0 0x%02X; VX8897 0x8A 0x%02X, 0x0D 0x%02X\n", a0,
                       a1, v8a, v0d);
            /* V2 guard: output P0 0x72 (after W3-W5), config P0 0x00, VX8897 regs 0x00. */
            if (r == RS_OK && (a0 != 0x72 || a1 != 0x00 || v8a != 0x00 || v0d != 0x00 ||
                               rs_build_v2_batch(a0, v8a, v0d, &b) != 0))
                r = RS_ERR_STATE;
        }
        int send = strcmp(args[0], "--send") == 0;
        if (r != RS_OK) { printf("guard failed: %s. Nothing sent.\n", rs_status_name(r)); rc = 1; }
        else {
            printf("%s %zu steps:\n", send ? "SENDING." : "DRY RUN, nothing sent.", b.n);
            print_batch(&b);
            if (send) {
                size_t failed = 0;
                r = rs_run_batch(t, &b, &failed);
                if (r != RS_OK) { printf("STOPPED at step %zu: %s. Nothing further sent.\n", failed, rs_status_name(r)); rc = 1; }
                else printf("sent: all %zu steps OK\n", b.n);
            }
        }
    }
    if (is_stream) {
        uint8_t ver = 0, r05 = 0, r06 = 0;
        rs_rx_status rx;
        int r = rs_fpga_read_version(t, &ver);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x20, 0x05, &r05);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x20, 0x06, &r06);
        if (r == RS_OK) r = rs_rx_read_status(t, &rx);
        if (r != RS_OK) { printf("guard reads failed: %s\n", rs_status_name(r)); rc = 1; }
        else {
            unsigned w = ((unsigned)rx.hdmi_07 << 8 | rx.hdmi_08) & 0xFFFu;
            unsigned h = ((unsigned)rx.hdmi_09 << 8 | rx.hdmi_0a) & 0xFFFu;
            int locked = (rx.io_6a & 0xE0) == 0xE0;
            printf("guard state: FPGA version 0x%02X, SYS_CTL 0x%02X, CLR_FMT 0x%02X; receiver %s, %u x %u, power IO 0x0C=0x%02X\n",
                   ver, r05, r06, locked ? "TMDS locked" : "NOT locked", w, h, rx.io_0c);
            static rs_batch b;
            /* r05 0x02 = work mode left set by a previous batch F run (stop only resets reg 0x08);
             * the planned packet is then the same approved F-WORK bytes. */
            if (ver != 0x64 || (r05 != 0x00 && r05 != 0x02) || r06 != 0x00 || !locked || w != 1920 || h != 1080 ||
                rs_build_fpga_stream_batch(r05, (unsigned)gcount, 65536, &b) != 0) {
                printf("guard failed: expected FPGA 64/(00 or 02)/00 and the receiver locked at 1920 x 1080\n");
                rc = 1;
            } else {
                int send = nargs >= 2;
                printf("%s Batch F, %zu steps:\n", send ? "SENDING." : "DRY RUN, nothing sent.", b.n);
                for (size_t k = 0; k < b.n; k++) {
                    const rs_step *sp = &b.step[k];
                    if (sp->kind == RS_STEP_WRITE) {
                        printf("  %zu WRITE ", k);
                        for (int q = 0; q < sp->len; q++) printf("%02x ", sp->pkt[q]);
                        printf("  %s\n", sp->note);
                    } else if (sp->kind == RS_STEP_SLEEP) printf("  %zu SLEEP %u ms  %s\n", k, sp->ms, sp->note);
                    else if (sp->kind == RS_STEP_STREAM)
                        printf("  %zu STREAM %u x %zu bytes, %u ms timeout each  %s\n", k, sp->count, sp->size, sp->ms, sp->note);
                }
                if (send) {
                    stream_stats ss;
                    memset(&ss, 0, sizeof ss);
                    ss.f = fopen(args[1], "wb");
                    if (!ss.f) { perror(args[1]); rc = 1; }
                    else {
                        size_t failed = 0;
                        r = rs_run_batch_ex(t, &b, &failed, stream_to_file, &ss);
                        fclose(ss.f);
                        if (r != RS_OK) { printf("batch F STOPPED at step %zu: %s\n", failed, rs_status_name(r)); rc = 1; }
                        else printf("batch F sent: all steps OK (stream stop sent)\n");
                        printf("stream: %zu transfers, %zu OK (%zu short), %zu timeouts, %zu errors, %zu bytes -> %s\n",
                               ss.calls, ss.ok, ss.short_xfers, ss.timeouts, ss.errors, ss.bytes, args[1]);
                        printf("first transfer lengths:");
                        for (size_t q = 0; q < ss.calls && q < 8; q++) printf(" %zu", ss.first_len[q]);
                        printf("\n");
                    }
                }
            }
        }
    }
    if (is_rxpower) {
        static rs_regval regs[128];
        int nr = rs_rmw_registers(RS_BATCH_P, RS_BATCH_P_COUNT, regs, 128);
        int r = nr < 0 ? RS_ERR_ARG : RS_OK;
        for (int k = 0; k < nr && r == RS_OK; k++) r = rs_i2c_read8(t, regs[k].addr8, regs[k].reg, &regs[k].value);
        if (r != RS_OK) { printf("register reads failed: %s\n", rs_status_name(r)); rc = 1; }
        else {
            printf("initial values (%d registers; the send must find exactly these):\n", nr);
            for (int k = 0; k < nr; k++)
                printf("  i2c 0x%02X reg 0x%02X = 0x%02X\n", regs[k].addr8, regs[k].reg, regs[k].value);
            static rs_batch b;
            int send = strcmp(args[0], "--send") == 0;
            if (rs_plan_rmw(RS_BATCH_P, RS_BATCH_P_COUNT, regs, (size_t)nr, &b) != 0) { printf("planning failed\n"); rc = 1; }
            else if (send) {
                /* Guard: every register must still hold the dry-run value, and the
                 * plan must be exactly the approved packet list. */
                int ok = (size_t)nr == RS_BATCH_P_EXPECTED_INIT_COUNT && b.n == RS_BATCH_P_APPROVED_COUNT;
                for (int k = 0; ok && k < nr; k++)
                    ok = regs[k].addr8 == RS_BATCH_P_EXPECTED_INIT[k].addr8 && regs[k].reg == RS_BATCH_P_EXPECTED_INIT[k].reg &&
                         regs[k].value == RS_BATCH_P_EXPECTED_INIT[k].value;
                for (size_t k = 0; ok && k < b.n; k++) ok = memcmp(b.step[k].pkt, RS_BATCH_P_APPROVED[k], 5) == 0;
                if (!ok) {
                    printf("GUARD FAILED: card state or plan differs from the approved dry run. Nothing sent.\n");
                    for (int k = 0; k < nr && (size_t)k < RS_BATCH_P_EXPECTED_INIT_COUNT; k++)
                        if (regs[k].value != RS_BATCH_P_EXPECTED_INIT[k].value)
                            printf("  i2c 0x%02X reg 0x%02X = 0x%02X, expected 0x%02X\n", regs[k].addr8, regs[k].reg,
                                   regs[k].value, RS_BATCH_P_EXPECTED_INIT[k].value);
                    rc = 1;
                } else {
                    size_t failed = 0;
                    r = rs_run_batch(t, &b, &failed);
                    if (r != RS_OK) {
                        printf("batch P STOPPED at write %zu: %s. Nothing further sent.\n", failed, rs_status_name(r));
                        rc = 1;
                    } else printf("batch P sent: all %zu writes OK\n", b.n);
                }
            } else {
                printf("DRY RUN, nothing sent. Batch P: %zu operations -> %zu writes:\n", RS_BATCH_P_COUNT, b.n);
                for (size_t k = 0; k < b.n; k++) {
                    printf("  %3zu WRITE ", k);
                    for (int q = 0; q < b.step[k].len; q++) printf("%02x ", b.step[k].pkt[q]);
                    printf("  %s\n", b.step[k].note);
                }
            }
        }
    }
    if (is_edid) {
        uint8_t cfg = 0, out = 0, r77 = 0, r76 = 0, r7d = 0;
        int r = rs_i2c_read8(t, 0xE8, 0x06, &cfg);
        if (r == RS_OK) r = rs_i2c_read8(t, 0xE8, 0x02, &out);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x64, 0x77, &r77);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x64, 0x76, &r76);
        if (r == RS_OK) r = rs_i2c_read8(t, 0x64, 0x7D, &r7d);
        if (r != RS_OK) { printf("guard reads failed: %s\n", rs_status_name(r)); rc = 1; }
        else {
            printf("guard state: PCA cfg0=0x%02X out0=0x%02X  repeater 0x77=0x%02X 0x76=0x%02X 0x7D=0x%02X\n",
                   cfg, out, r77, r76, r7d);
            static rs_batch b;
            if (cfg != 0x00 || r77 != 0x00 || rs_build_edid_batch(edid, out, &b) != 0) {
                printf("guard failed: expected cfg0=0x00, repeater 0x77=0x00, hot-plug pin low\n");
                rc = 1;
            } else {
                int send = strcmp(args[0], "--send") == 0;
                printf("%s Batch E, %zu steps:\n", send ? "SENDING." : "DRY RUN, nothing sent.", b.n);
                for (size_t k = 0; k < b.n; k++) {
                    const rs_step *sp = &b.step[k];
                    if (sp->kind == RS_STEP_WRITE) {
                        int is_edid_byte = sp->pkt[1] == 0x36;
                        if (is_edid_byte && sp->pkt[3] > 2 && sp->pkt[3] < 0xfe) continue;
                        printf("  %3zu WRITE ", k);
                        for (int q = 0; q < sp->len; q++) printf("%02x ", sp->pkt[q]);
                        printf("  %s\n", sp->note);
                        if (is_edid_byte && sp->pkt[3] == 2) printf("      ... 250 more EDID RAM writes, 01 36 01 <offset> <EDID byte> ...\n");
                    } else if (sp->kind == RS_STEP_SLEEP) printf("  %3zu SLEEP %u ms  %s\n", k, sp->ms, sp->note);
                    else printf("  %3zu POLL  i2c 0x%02X reg 0x%02X until bits 0x%02X set, max %u ms  %s\n", k,
                                sp->addr8, sp->reg, sp->mask, sp->ms, sp->note);
                }
                if (send) {
                    rs_allowlist_set_edid(edid);
                    size_t failed = 0;
                    r = rs_run_batch(t, &b, &failed);
                    rs_allowlist_set_edid(NULL);
                    if (r != RS_OK) {
                        printf("batch E STOPPED at step %zu: %s. Nothing further sent.\n", failed, rs_status_name(r));
                        rc = 1;
                    } else {
                        printf("batch E sent: all %zu steps OK\n", b.n);
                        int mism = 0;
                        for (int k = 0; k < 256; k++) {
                            uint8_t v = 0;
                            r = rs_i2c_read8(t, 0x6C, (uint8_t)k, &v);
                            if (r != RS_OK) { printf("readback failed at 0x%02x: %s\n", k, rs_status_name(r)); rc = 1; break; }
                            if (v != edid[k]) mism++;
                        }
                        if (r == RS_OK) printf("EDID RAM readback: %d of 256 bytes differ\n", mism);
                        if (mism) rc = 1;
                        uint8_t st7d = 0;
                        if (rs_i2c_read8(t, 0x64, 0x7D, &st7d) == RS_OK) printf("repeater 0x7D (EDID status) = 0x%02X\n", st7d);
                    }
                }
            }
        }
    }
    if (is_dump) {
        for (unsigned long k = 0; k < gcount; k++) {
            uint8_t v = 0;
            int r = rs_i2c_read8_bus(t, (uint8_t)gaddr, (uint8_t)(greg + k), is_dump1 ? 1u : 0u, &v);
            if ((k % 16) == 0) printf("%s%02lx:", k ? "\n" : "", greg + k);
            if (r == RS_OK) printf(" %02x", v);
            else { printf(" --\n%s at reg 0x%02lx, stopping\n", rs_status_name(r), greg + k); rc = 1; break; }
        }
        printf("\n");
    }
    if (is_get) {
        uint8_t v = 0;
        int r = rs_i2c_read8(t, (uint8_t)gaddr, (uint8_t)greg, &v);
        if (r == RS_OK) printf("i2c 0x%02lx reg 0x%02lx = 0x%02X\n", gaddr, greg, v);
        else { printf("i2c 0x%02lx reg 0x%02lx: %s\n", gaddr, greg, rs_status_name(r)); rc = 1; }
    }
    t->close(t);
    fclose(log);
    printf("transcript: %s\n", tpath);
    return rc;
}
