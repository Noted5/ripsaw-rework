/* Real USB transport: libusb bulk transfers, allowlist-gated and logged. */
#include <libusb.h>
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
    FILE *log;
    int claimed;
} rs_usb;

static void log_note(FILE *f, const char *msg, const char *extra)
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
        log_note(u->log, "REFUSED before send:", id ? id : "IN endpoint used for OUT");
        rs_tr_write(u->log, &e);
        return RS_ERR_REFUSED;
    }
    if (len > (size_t)INT32_MAX) return RS_ERR_ARG;
    int got = 0;
    int r = libusb_bulk_transfer(u->h, ep, (unsigned char *)(uintptr_t)data, (int)len, &got,
                                 timeout_ms);
    e.status = map_err(r);
    e.transferred = (size_t)(got > 0 ? got : 0);
    log_note(u->log, "allowlist", id);
    if (r) log_note(u->log, "libusb:", libusb_error_name(r));
    rs_tr_write(u->log, &e);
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
    if (r) log_note(u->log, "libusb:", libusb_error_name(r));
    rs_tr_write(u->log, &e);
    if (transferred) *transferred = e.transferred;
    return e.status;
}

static void usb_close(rs_transport *t)
{
    rs_usb *u = (rs_usb *)t;
    if (u->claimed) {
        int r = libusb_release_interface(u->h, 0);
        log_note(u->log, "release interface 0:", libusb_error_name(r));
    }
    if (u->h) libusb_close(u->h);
    if (u->ctx) libusb_exit(u->ctx);
    log_note(u->log, "closed", NULL);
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
    u->base.bulk_out = usb_out;
    u->base.bulk_in = usb_in;
    u->base.close = usb_close;
    int r = libusb_init_context(&u->ctx, NULL, 0);
    if (r) { *detail = libusb_error_name(r); free(u); return NULL; }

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
        free(u);
        *status = RS_ERR_NO_DEVICE;
        *detail = "1532:0D00 not found";
        return NULL;
    }
    r = libusb_open(dev, &u->h);
    log_note(u->log, "open 1532:0D00:", libusb_error_name(r));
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
            log_note(u->log, "GET_DESCRIPTOR(string, serial):", k < 0 ? libusb_error_name(k) : "OK");
            if (k < 0) info->serial[0] = '\0';
        }
    }
    int active = libusb_kernel_driver_active(u->h, 0);
    log_note(u->log, "kernel driver active on interface 0:",
             active == 1 ? "yes" : active == 0 ? "no" : libusb_error_name(active));
    r = libusb_claim_interface(u->h, 0);
    log_note(u->log, "claim interface 0:", libusb_error_name(r));
    if (r) { *detail = libusb_error_name(r); *status = map_err(r); usb_close(&u->base); return NULL; }
    u->claimed = 1;
    *status = RS_OK;
    return &u->base;
}
