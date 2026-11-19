/* Write batches (decision 004): a list of steps built from the spec, printed
 * as a dry run for review and sent only after the user approves them. */
#ifndef RS_BATCH_H
#define RS_BATCH_H
#include <stddef.h>
#include <stdint.h>

enum rs_step_kind { RS_STEP_WRITE, RS_STEP_SLEEP, RS_STEP_POLL };

typedef struct {
    enum rs_step_kind kind;
    uint8_t pkt[8];  /* WRITE: packet on EP 0x01 */
    uint8_t len;
    unsigned ms;     /* SLEEP: duration; POLL: timeout */
    uint8_t addr8, reg, mask; /* POLL: wait until (reg & mask) == mask */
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

/* Sends a batch step by step and stops at the first failure.
 * Returns RS_OK, or the failing status with *failed_step set. */
int rs_run_batch(rs_transport *t, const rs_batch *b, size_t *failed_step);

#endif
