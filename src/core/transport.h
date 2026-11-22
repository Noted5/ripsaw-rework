/* USB transport interface: real (libusb) and replay implementations. */
#ifndef RS_TRANSPORT_H
#define RS_TRANSPORT_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum rs_status {
    RS_OK = 0,
    RS_ERR_REFUSED = -1,   /* blocked by the allowlist */
    RS_ERR_IO = -2,
    RS_ERR_TIMEOUT = -3,
    RS_ERR_NO_DEVICE = -4,
    RS_ERR_MISMATCH = -5,  /* replay: packet differs from the recording */
    RS_ERR_ARG = -6,
    RS_ERR_STATE = -7,     /* device state differs from what a guarded step requires */
};

/* Receives stream data; status is an rs_status for that transfer. */
typedef void (*rs_stream_sink)(void *ctx, const uint8_t *data, size_t len, int status);

typedef struct rs_transport rs_transport;
struct rs_transport {
    /* Bulk OUT. *transferred may be NULL. */
    int (*bulk_out)(rs_transport *t, uint8_t ep, const uint8_t *data, size_t len,
                    size_t *transferred, unsigned timeout_ms);
    /* Bulk IN into buf (capacity cap). *transferred receives the length. */
    int (*bulk_in)(rs_transport *t, uint8_t ep, uint8_t *buf, size_t cap,
                   size_t *transferred, unsigned timeout_ms);
    void (*close)(rs_transport *t);
    /* Optional: `count` bulk IN transfers of `size` bytes on ep, overlapped,
     * delivered to sink in order. NULL means callers fall back to bulk_in. */
    int (*stream_in)(rs_transport *t, uint8_t ep, unsigned count, size_t size, unsigned timeout_ms,
                     rs_stream_sink sink, void *ctx);
    /* Optional: continuous overlapped bulk IN until *stop becomes non-zero,
     * the device disappears (RS_ERR_NO_DEVICE) or the stream times out
     * repeatedly (RS_ERR_TIMEOUT). Blocks the calling thread. */
    int (*stream_run)(rs_transport *t, uint8_t ep, size_t size, unsigned timeout_ms, rs_stream_sink sink, void *ctx,
                      volatile int *stop);
    /* Optional: switches the transcript to f (any thread, also while streaming) and returns the
     * previous one for the caller to close. NULL: the transport keeps no switchable transcript. */
    FILE *(*set_log)(rs_transport *t, FILE *f);
    /* Set by rs_i2c_read8_bus when a command reply timed out: a late reply may still be waiting on
     * EP 0x81, so the next read empties it first (review item 5). Zero-initialise. */
    int cmd_reply_stale;
};

const char *rs_status_name(int status);

/* Replay transport from transcript text (see transcript.h for the format).
 * Each bulk_out must equal the next recorded OUT; bulk_in returns the next
 * recorded IN. Returns NULL on parse error. */
rs_transport *rs_replay_open_mem(const char *text);

#endif
