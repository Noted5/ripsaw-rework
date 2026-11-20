/* Write batches (decision 004): a list of steps built from the spec, printed
 * as a dry run for review and sent only after the user approves them. */
#ifndef RS_BATCH_H
#define RS_BATCH_H
#include <stddef.h>
#include <stdint.h>

enum rs_step_kind { RS_STEP_WRITE, RS_STEP_SLEEP, RS_STEP_POLL, RS_STEP_STREAM, RS_STEP_EXPECT };

typedef struct {
    enum rs_step_kind kind;
    uint8_t pkt[8];  /* WRITE: packet on EP 0x01 */
    uint8_t len;
    unsigned ms;     /* SLEEP: duration; POLL: timeout */
    uint8_t addr8, reg, mask; /* POLL: wait until (reg & mask) == mask */
    uint8_t value;   /* EXPECT: read addr8/reg once; stop with RS_ERR_STATE unless == value */
    unsigned count;  /* STREAM: number of bulk IN transfers on EP 0x83 */
    size_t size;     /* STREAM: bytes per transfer */
    const char *note;
} rs_step;

#define RS_BATCH_MAX 300
typedef struct {
    rs_step step[RS_BATCH_MAX];
    size_t n;
} rs_batch;

/* Offset of the HDMI physical address (the two bytes after the HDMI vendor
 * block's IEEE OUI 00-0C-03) in a 256-byte EDID, or -1 if there is none. */
int rs_edid_spa_location(const uint8_t edid[256]);

/* Batch E (spec §5.4, docs/batches/E-edid.md): load a 256-byte EDID into
 * ADV7604 port A and pulse hot-plug. pca_out0 is the current PCA9539A output
 * port 0 value (pin 2 must be 0). Returns 0 or -1 on invalid input. */
int rs_build_edid_batch(const uint8_t edid[256], uint8_t pca_out0, rs_batch *b);

#include "transport.h"

/* Read-modify-write operation: new = (old & ~mask) | (bits & mask). */
typedef struct {
    uint8_t addr8, reg, mask, bits;
    const char *note;
} rs_rmw;

typedef struct {
    uint8_t addr8, reg, value;
} rs_regval;

/* Distinct registers touched by ops, in first-use order. Returns the count,
 * or -1 if cap is too small. */
int rs_rmw_registers(const rs_rmw *ops, size_t n, rs_regval *out, size_t cap);

/* Plans ops against the initial register values (as read from the card):
 * applies them in order to a shadow copy and emits one write step per op that
 * changes its register. Returns 0, or -1 if a register has no initial value
 * or the batch is full. */
int rs_plan_rmw(const rs_rmw *ops, size_t n, const rs_regval *initial, size_t ninit, rs_batch *b);

/* Batch F (docs/batches/F-fpga-stream.md): FPGA input format 1920x1080 60p
 * UYVY, work mode, stream start, `transfers` bulk reads of `size` bytes on
 * EP 0x83, stream stop. reg05 is the value read from FPGA reg 0x05 (SYS_CTL).
 * Returns 0, or -1 on invalid input. */
int rs_build_fpga_stream_batch(uint8_t reg05, unsigned transfers, size_t size, rs_batch *b);


/* As rs_run_batch, with a sink for RS_STEP_STREAM data (may be NULL). A
 * stream transfer that times out or fails is passed to the sink with its
 * status and does not stop the batch, so that the stop step is always sent. */
int rs_run_batch_ex(rs_transport *t, const rs_batch *b, size_t *failed_step, rs_stream_sink sink, void *ctx);

/* Batch L (docs/batches/L-live-capture.md): the real capture start. FPGA format
 * 1920x1080 60p UYVY and work mode, 100 ms, `transfers` bulk reads of `size`
 * bytes on EP 0x83, then work mode off. FPGA reg 0x08 is not written. */
int rs_build_live_batch(uint8_t reg05, unsigned transfers, size_t size, rs_batch *b);

/* Batch R (docs/batches/R-restart.md): stream start as the driver restarts it.
 * FPGA format (1920x1080 60p UYVY), FX3 flush (opcode 0x14), 100 ms, idle,
 * 100 ms, work mode, 100 ms. No stream step (the caller streams). */
int rs_build_run_start(rs_batch *b);
/* The same start sequence for another mode: res/fr must be F-RES/F2-RES and F-FR/F2-FR codes. */
int rs_build_run_start_mode(rs_batch *b, uint8_t res, uint8_t fr);
/* Stream stop as the driver's recovery: idle, then FX3 flush (opcode 0x14). */
int rs_build_run_stop(rs_batch *b);

/* Batch V1 (docs/batches/V-board-config.md): PCA9539A port 1 pin 7 output low.
 * out1/cfg1 are the values read from PCA registers 3 and 7. */
int rs_build_v1_batch(uint8_t out1, uint8_t cfg1, rs_batch *b);

/* Batch V2: VX8897 SetMode(1): reset pulse on PCA9539A port 0 pin 4, then
 * SetAllOutputMode(1) (VX8897 reg 0x8A bit 1, reg 0x0D bit 7) with the
 * post-reset values required to be vx8a/vx0d. out0 is PCA output port 0. */
int rs_build_v2_batch(uint8_t out0, uint8_t vx8a, uint8_t vx0d, rs_batch *b);

/* Sends a batch step by step and stops at the first failure.
 * Returns RS_OK, or the failing status with *failed_step set. */
int rs_run_batch(rs_transport *t, const rs_batch *b, size_t *failed_step);

#endif
