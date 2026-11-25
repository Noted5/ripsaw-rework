/* Capture engine core: a frame ring buffer and a frame assembler that turns
 * the parsed stream into complete frames. No USB, no UI: testable offline.
 * Thread model: one producer (the USB I/O thread) and one consumer. */
#ifndef RS_CAPTURE_H
#define RS_CAPTURE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "parser.h"

typedef struct rs_ring rs_ring;

typedef struct {
    size_t len;
    uint8_t id;       /* unit id from the stream header */
    uint64_t seq;     /* 0, 1, 2, ... in commit order */
    uint64_t t_ns;    /* host monotonic time at completion */
    uint64_t t_start_ns; /* host monotonic time the unit's header was parsed (first bytes arrived) */
} rs_frame_info;

/* `slots` frames of up to `frame_size` bytes each. NULL on failure. */
rs_ring *rs_ring_create(unsigned slots, size_t frame_size);
void rs_ring_destroy(rs_ring *r);

/* Producer: get the slot to fill. If the ring is full, the oldest frame is
 * dropped (counted) so the producer never blocks. */
uint8_t *rs_ring_begin(rs_ring *r);
void rs_ring_commit(rs_ring *r, size_t len, uint8_t id, uint64_t t_ns);
/* As rs_ring_commit, also recording when the unit started (rs_ring_commit uses t_ns for both). */
void rs_ring_commit_span(rs_ring *r, size_t len, uint8_t id, uint64_t t_start_ns, uint64_t t_ns);
void rs_ring_abort(rs_ring *r);

/* Consumer: copy the oldest frame into buf (capacity cap). Waits up to
 * timeout_ms for one. Returns true and fills *info on success. */
bool rs_ring_pop(rs_ring *r, uint8_t *buf, size_t cap, rs_frame_info *info, unsigned timeout_ms);
/* As rs_ring_pop without copying: *buf must be a caller-owned buffer of the ring's frame size; it is
 * exchanged with the oldest frame's buffer (the caller then owns that one). */
bool rs_ring_pop_swap(rs_ring *r, uint8_t **buf, rs_frame_info *info, unsigned timeout_ms);

uint64_t rs_ring_dropped(rs_ring *r);
unsigned rs_ring_count(rs_ring *r);

/* Frame assembler: parser -> ring. Only units with a valid trailer and exactly
 * `frame_size` payload bytes are committed. */
#define RS_BAD_FILLS 8

typedef enum { RS_REJ_BLOCK16K, RS_REJ_LINES, RS_REJ_OTHER, RS_REJ_LONG } rs_reject_kind;

/* How a rejected unit's payload length differs from the frame size (line_bytes 0: no line test). */
rs_reject_kind rs_classify_fill(size_t fill, size_t frame_size, size_t line_bytes);

typedef struct {
    uint64_t frames_ok, frames_incomplete, frames_bad_trailer, frames_truncated, frames_oversize;
    uint64_t side_bytes;
    size_t last_bad_fill; /* payload length of the most recent rejected unit (diagnostics) */
    /* rejected units by size (diagnostics, 2026-11-22): short by whole 16 KiB blocks (the driver's
     * "lost transfer" test), short by whole picture lines, short by something else, too long */
    uint64_t rej_block16k, rej_lines, rej_other, rej_long;
    size_t bad_fills[RS_BAD_FILLS]; /* payload lengths of the last rejected units, oldest first once full */
    unsigned bad_fill_count;        /* total rejected units recorded (index = count % RS_BAD_FILLS) */
    unsigned bad_run;               /* rejected units since the last good frame; read with rs_asm_bad_run */
    unsigned bad_run_peak;          /* longest bad_run since the last rs_asm_take_bad_run_peak */
    uint64_t rejected;              /* all rejected units; read with rs_asm_rejected */
} rs_asm_stats;

typedef struct {
    rs_ring *ring;
    size_t frame_size;
    size_t line_bytes; /* bytes per picture line, for rs_classify_fill (0: unknown) */
    uint8_t *slot;   /* slot being filled, or NULL */
    size_t fill;
    bool overflow;
    uint8_t id;
    uint64_t slot_start_ns; /* when the current unit's header was parsed */
    uint64_t (*clock_ns)(void);
    void (*side_cb)(void *ctx, const uint8_t *p, size_t n); /* optional: side-block (audio) bytes */
    void *side_ctx;
    rs_parser parser;
    rs_asm_stats st;
} rs_assembler;

/* clock_ns may be NULL (then a monotonic clock is used). */
void rs_asm_init(rs_assembler *a, rs_ring *ring, size_t frame_size, uint64_t (*clock_ns)(void));
void rs_asm_feed(rs_assembler *a, const uint8_t *data, size_t len);
/* Rejected units in a row since the last good frame. Safe to call from another thread than the feeder. */
unsigned rs_asm_bad_run(const rs_assembler *a);
/* Longest run of rejected units since the previous call (resets it). A run can end between two checks
 * when good units follow quickly; the peak still shows it. Any thread. */
unsigned rs_asm_take_bad_run_peak(rs_assembler *a);
/* All rejected units so far (truncated, bad trailer, wrong size). Any thread. */
uint64_t rs_asm_rejected(const rs_assembler *a);

/* Rejected units per time window (tumbling window): steady stutter that never produces a long run. */
typedef struct {
    uint64_t t0_ns, rej0;
} rs_rej_window;
/* Rejected units counted in the current window of win_ns (a new window starts when it has elapsed).
 * rej_total is the running total (rs_asm_rejected). */
uint64_t rs_rej_window_count(rs_rej_window *w, uint64_t now_ns, uint64_t rej_total, uint64_t win_ns);

uint64_t rs_monotonic_ns(void);

/* Frames missing between two consecutive frame ids. The card counts
 * 0x01..0xFF and wraps to 0x01 (0x00 is skipped; observed 2026-11-20). */
unsigned rs_frame_id_gap(uint8_t prev, uint8_t next);

#endif
