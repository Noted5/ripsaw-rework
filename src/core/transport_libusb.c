/* Real USB transport: libusb bulk transfers, allowlist-gated and logged. */
#include <libusb.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "allowlist.h"
#include "transcript.h"
#include "usb.h"

typedef struct {
    rs_transport base;
    libusb_context *ctx;
    libusb_device_handle *h;
    FILE *log;          /* guarded by logmu: writes come from the caller's thread and the stream thread */
    pthread_mutex_t logmu;
    int claimed;
} rs_usb;

static void log_note_f(FILE *f, const char *msg, const char *extra);

static void log_note(rs_usb *u, const char *msg, const char *extra)
{
    pthread_mutex_lock(&u->logmu);
    log_note_f(u->log, msg, extra);
    pthread_mutex_unlock(&u->logmu);
}

static void tr_write(rs_usb *u, const rs_tr_entry *e)
{
    pthread_mutex_lock(&u->logmu);
    rs_tr_write(u->log, e);
    pthread_mutex_unlock(&u->logmu);
}

static FILE *usb_set_log(rs_transport *t, FILE *f)
{
    rs_usb *u = (rs_usb *)t;
    if (f == NULL) return NULL;
    pthread_mutex_lock(&u->logmu);
    FILE *old = u->log;
    u->log = f;
    pthread_mutex_unlock(&u->logmu);
    return old;
}

static void log_note_f(FILE *f, const char *msg, const char *extra)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    char buf[32];
    struct tm tmv;
    localtime_r(&ts.tv_sec, &tmv);
    strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%S", &tmv);
    fprintf(f, "# %s.%03ld %s%s%s\n", buf, ts.tv_nsec / 1000000, msg, extra ? " " : "",
            extra ? extra : "");
    fflush(f);
}

static int map_err(int r)
{
    switch (r) {
    case LIBUSB_SUCCESS: return RS_OK;
    case LIBUSB_ERROR_TIMEOUT: return RS_ERR_TIMEOUT;
    case LIBUSB_ERROR_NO_DEVICE: return RS_ERR_NO_DEVICE;
    default: return RS_ERR_IO;
    }
}

static int usb_out(rs_transport *t, uint8_t ep, const uint8_t *data, size_t len,
                   size_t *transferred, unsigned timeout_ms)
{
    rs_usb *u = (rs_usb *)t;
    rs_tr_entry e = {0};
    e.is_in = false;
    e.ep = ep;
    e.len = len;
    e.data_len = len < RS_TR_MAX_DATA ? len : RS_TR_MAX_DATA;
    memcpy(e.data, data, e.data_len);
    const char *id = NULL;
    if ((ep & 0x80) != 0 || !rs_allowlist_check(ep, data, len, &id)) {
        e.status = RS_ERR_REFUSED;
        log_note(u, "REFUSED before send:", id ? id : "IN endpoint used for OUT");
        tr_write(u, &e);
        return RS_ERR_REFUSED;
    }
    if (len > (size_t)INT32_MAX) return RS_ERR_ARG;
    int got = 0;
    int r = libusb_bulk_transfer(u->h, ep, (unsigned char *)(uintptr_t)data, (int)len, &got,
                                 timeout_ms);
    e.status = map_err(r);
    e.transferred = (size_t)(got > 0 ? got : 0);
    log_note(u, "allowlist", id);
    if (r) log_note(u, "libusb:", libusb_error_name(r));
    tr_write(u, &e);
    if (transferred) *transferred = e.transferred;
    return e.status;
}

static int usb_in(rs_transport *t, uint8_t ep, uint8_t *buf, size_t cap, size_t *transferred,
                  unsigned timeout_ms)
{
    rs_usb *u = (rs_usb *)t;
    if ((ep & 0x80) == 0 || cap > (size_t)INT32_MAX) return RS_ERR_ARG;
    int got = 0;
    int r = libusb_bulk_transfer(u->h, ep, buf, (int)cap, &got, timeout_ms);
    rs_tr_entry e = {0};
    e.is_in = true;
    e.ep = ep;
    e.len = cap;
    e.status = map_err(r);
    e.transferred = (size_t)(got > 0 ? got : 0);
    e.data_len = e.transferred < RS_TR_MAX_DATA ? e.transferred : RS_TR_MAX_DATA;
    memcpy(e.data, buf, e.data_len);
    if (r) log_note(u, "libusb:", libusb_error_name(r));
    tr_write(u, &e);
    if (transferred) *transferred = e.transferred;
    return e.status;
}

/* ---- overlapped stream reader ---- */
#define RS_INFLIGHT_MAX 64
#define RS_INFLIGHT_DEFAULT 64 /* 4 MiB, about 16 ms of 1080p60 (was 32 until 2026-11-24, decision 017) */
#define RS_MAX_CONSEC_TIMEOUTS 16
#define RS_MAX_CONSEC_ERRORS 64       /* failed transfers in a row (not timeouts) that end the stream */
#define RS_MAX_EVENT_ERRORS 100       /* event-loop failures in a row before giving up on the transfers */

typedef struct {
    rs_usb *u;
    rs_stream_sink sink;
    void *ctx;
    unsigned count, submitted, completed, inflight, consec_timeouts, consec_errors;
    int stopping, fatal;
    volatile int *stop; /* continuous mode when count == 0 */
    size_t bytes, ok, timeouts, errors;
} rs_stream_run;

static void LIBUSB_CALL stream_cb(struct libusb_transfer *x)
{
    rs_stream_run *run = x->user_data;
    run->inflight--;
    run->completed++;
    int st;
    switch (x->status) {
    case LIBUSB_TRANSFER_COMPLETED: st = RS_OK; break;
    case LIBUSB_TRANSFER_TIMED_OUT: st = RS_ERR_TIMEOUT; break;
    case LIBUSB_TRANSFER_NO_DEVICE: st = RS_ERR_NO_DEVICE; break;
    case LIBUSB_TRANSFER_CANCELLED: st = RS_ERR_IO; break;
    default: st = RS_ERR_IO; break;
    }
    if (x->status != LIBUSB_TRANSFER_CANCELLED && run->sink)
        run->sink(run->ctx, x->buffer, (size_t)(x->actual_length > 0 ? x->actual_length : 0), st);
    run->bytes += (size_t)(x->actual_length > 0 ? x->actual_length : 0);
    if (st == RS_OK) { run->ok++; run->consec_timeouts = 0; run->consec_errors = 0; }
    else if (st == RS_ERR_TIMEOUT) { run->timeouts++; run->consec_timeouts++; }
    else if (x->status != LIBUSB_TRANSFER_CANCELLED) { run->errors++; run->consec_errors++; }
    if (st != RS_OK && x->status != LIBUSB_TRANSFER_CANCELLED) {
        char note[96];
        snprintf(note, sizeof note, "transfer %u status %d actual %d", run->completed, (int)x->status, x->actual_length);
        log_note(run->u, "stream:", note);
    }
    if (st == RS_ERR_NO_DEVICE) { run->fatal = RS_ERR_NO_DEVICE; run->stopping = 1; }
    if (run->consec_timeouts >= RS_MAX_CONSEC_TIMEOUTS) { run->stopping = 1; if (!run->fatal) run->fatal = RS_ERR_TIMEOUT; }
    if (run->consec_errors >= RS_MAX_CONSEC_ERRORS) { run->stopping = 1; if (!run->fatal) run->fatal = RS_ERR_IO; } /* no endless resubmit loop */
    if (run->stop && __atomic_load_n(run->stop, __ATOMIC_ACQUIRE)) run->stopping = 1;
    if (!run->stopping && (run->count == 0 || run->submitted < run->count)) {
        if (libusb_submit_transfer(x) == 0) { run->submitted++; run->inflight++; }
        else run->stopping = 1;
    }
}

static int usb_stream_common(rs_transport *t, uint8_t ep, unsigned count, size_t size, unsigned timeout_ms,
                             rs_stream_sink sink, void *ctx, volatile int *stop)
{
    rs_usb *u = (rs_usb *)t;
    if ((ep & 0x80) == 0 || size == 0 || size > (size_t)INT32_MAX || (count == 0 && stop == NULL)) return RS_ERR_ARG;
    rs_stream_run run;
    memset(&run, 0, sizeof run);
    run.u = u;
    run.sink = sink;
    run.ctx = ctx;
    run.count = count;
    run.stop = stop;
    unsigned inflight = RS_INFLIGHT_DEFAULT;
    const char *ev = getenv("RS_INFLIGHT"); /* experiment knob: transfers kept in flight */
    if (ev) { long v = strtol(ev, NULL, 10); if (v >= 2 && v <= RS_INFLIGHT_MAX) inflight = (unsigned)v; }
    struct libusb_transfer *xf[RS_INFLIGHT_MAX] = {0};
    unsigned char *bufs[RS_INFLIGHT_MAX] = {0};
    int result = RS_OK;
    int abandoned = 0; /* before any goto out */
    char note[160];
    snprintf(note, sizeof note, "start: ep 0x%02x, %u transfers of %zu bytes, %u in flight", ep, count, size, inflight);
    log_note(u, "stream", note);
    for (unsigned i = 0; i < inflight; i++) {
        xf[i] = libusb_alloc_transfer(0);
        bufs[i] = malloc(size);
        if (!xf[i] || !bufs[i]) { result = RS_ERR_IO; goto out; }
        libusb_fill_bulk_transfer(xf[i], u->h, ep, bufs[i], (int)size, stream_cb, &run, timeout_ms);
    }
    for (unsigned i = 0; i < inflight && (count == 0 || run.submitted < count); i++) {
        int r = libusb_submit_transfer(xf[i]);
        if (r) { log_note(u, "stream submit:", libusb_error_name(r)); result = map_err(r); break; }
        run.submitted++;
        run.inflight++;
    }
    int cancelled = 0;
    unsigned event_errors = 0;
    while (run.inflight > 0) {
        if (!cancelled && (run.stopping || (stop && __atomic_load_n(stop, __ATOMIC_ACQUIRE)))) {
            run.stopping = 1;
            for (unsigned i = 0; i < inflight; i++) libusb_cancel_transfer(xf[i]);
            cancelled = 1;
        }
        struct timeval tv = {0, 20000}; /* 20 ms: a stop is noticed quickly (was 100 ms) */
        int r = libusb_handle_events_timeout_completed(u->ctx, &tv, NULL);
        if (r && r != LIBUSB_ERROR_INTERRUPTED) {
            log_note(u, "stream events:", libusb_error_name(r));
            run.stopping = 1;
            for (unsigned i = 0; i < inflight; i++) libusb_cancel_transfer(xf[i]);
            if (++event_errors >= RS_MAX_EVENT_ERRORS) {
                /* the event loop keeps failing: stop waiting. Transfers still in flight are left
                 * allocated on purpose (freeing them while libusb may still use them is unsafe). */
                log_note(u, "stream events:", "giving up; in-flight transfers abandoned");
                abandoned = 1;
                if (!run.fatal) run.fatal = RS_ERR_IO;
                break;
            }
        } else {
            event_errors = 0;
        }
    }
out:
    for (unsigned i = 0; i < inflight && !abandoned; i++) {
        if (xf[i]) libusb_free_transfer(xf[i]);
        free(bufs[i]);
    }
    snprintf(note, sizeof note, "end: %u completed, %zu ok, %zu timeouts, %zu errors, %zu bytes", run.completed, run.ok,
             run.timeouts, run.errors, run.bytes);
    log_note(u, "stream", note);
    if (run.fatal && !(count > 0 && run.fatal == RS_ERR_TIMEOUT)) return run.fatal;
    return result;
}

static int usb_stream_in(rs_transport *t, uint8_t ep, unsigned count, size_t size, unsigned timeout_ms,
                         rs_stream_sink sink, void *ctx)
{
    return usb_stream_common(t, ep, count, size, timeout_ms, sink, ctx, NULL);
}

static int usb_stream_run(rs_transport *t, uint8_t ep, size_t size, unsigned timeout_ms, rs_stream_sink sink, void *ctx,
                          volatile int *stop)
{
    if (stop == NULL) return RS_ERR_ARG;
    return usb_stream_common(t, ep, 0, size, timeout_ms, sink, ctx, stop);
}

static void usb_close(rs_transport *t)
{
    rs_usb *u = (rs_usb *)t;
    if (u->claimed) {
        int r = libusb_release_interface(u->h, 0);
        log_note(u, "release interface 0:", libusb_error_name(r));
    }
    if (u->h) libusb_close(u->h);
    if (u->ctx) libusb_exit(u->ctx);
    log_note(u, "closed", NULL);
    pthread_mutex_destroy(&u->logmu);
    free(u);
}

rs_transport *rs_usb_open(FILE *transcript, rs_usb_info *info, int *status, const char **detail)
{
    *status = RS_ERR_IO;
    *detail = "";
    if (transcript == NULL) { *status = RS_ERR_ARG; return NULL; }
    rs_usb *u = calloc(1, sizeof *u);
    if (u == NULL) return NULL;
    u->log = transcript;
    pthread_mutex_init(&u->logmu, NULL);
    u->base.set_log = usb_set_log;
    u->base.bulk_out = usb_out;
    u->base.bulk_in = usb_in;
    u->base.close = usb_close;
    u->base.stream_in = usb_stream_in;
    u->base.stream_run = usb_stream_run;
    int r = libusb_init_context(&u->ctx, NULL, 0);
    if (r) { *detail = libusb_error_name(r); pthread_mutex_destroy(&u->logmu); free(u); return NULL; }

    libusb_device **list = NULL;
    ssize_t n = libusb_get_device_list(u->ctx, &list);
    libusb_device *dev = NULL;
    for (ssize_t i = 0; i < n; i++) {
        struct libusb_device_descriptor dd;
        if (libusb_get_device_descriptor(list[i], &dd) == 0 && dd.idVendor == RS_VID &&
            dd.idProduct == RS_PID) {
            dev = list[i];
            if (info) {
                info->bcd_device = dd.bcdDevice;
                info->speed = libusb_get_device_speed(dev);
                info->bus = libusb_get_bus_number(dev);
                info->address = libusb_get_device_address(dev);
            }
            break;
        }
    }
    if (dev == NULL) {
        libusb_free_device_list(list, 1);
        libusb_exit(u->ctx);
        pthread_mutex_destroy(&u->logmu);
        free(u);
        *status = RS_ERR_NO_DEVICE;
        *detail = "1532:0D00 not found";
        return NULL;
    }
    r = libusb_open(dev, &u->h);
    log_note(u, "open 1532:0D00:", libusb_error_name(r));
    libusb_free_device_list(list, 1);
    if (r) { *detail = libusb_error_name(r); *status = map_err(r); usb_close(&u->base); return NULL; }
    if (info) {
        struct libusb_device_descriptor dd;
        info->serial[0] = '\0';
        if (libusb_get_device_descriptor(libusb_get_device(u->h), &dd) == 0 && dd.iSerialNumber) {
            /* Standard GET_DESCRIPTOR(STRING); allowed without an entry. */
            int k = libusb_get_string_descriptor_ascii(u->h, dd.iSerialNumber,
                                                       (unsigned char *)info->serial,
                                                       (int)sizeof info->serial);
            log_note(u, "GET_DESCRIPTOR(string, serial):", k < 0 ? libusb_error_name(k) : "OK");
            if (k < 0) info->serial[0] = '\0';
        }
    }
    int active = libusb_kernel_driver_active(u->h, 0);
    log_note(u, "kernel driver active on interface 0:",
             active == 1 ? "yes" : active == 0 ? "no" : libusb_error_name(active));
    r = libusb_claim_interface(u->h, 0);
    log_note(u, "claim interface 0:", libusb_error_name(r));
    if (r) { *detail = libusb_error_name(r); *status = map_err(r); usb_close(&u->base); return NULL; }
    u->claimed = 1;
    *status = RS_OK;
    return &u->base;
}
