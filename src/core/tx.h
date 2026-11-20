/* ADV7511 HDMI transmitter (pass-through): approved bring-up T1 -> T2 -> T3 and
 * hot-plug supervision. A hot-plug drop resets the ADV7511 (docs/batches/T-hdmi-transmitter.md),
 * so the owner of the device calls rs_tx_poll() about once a second. */
#ifndef RS_TX_H
#define RS_TX_H
#include <stddef.h>
#include <stdint.h>

#include "transport.h"

typedef struct {
    uint8_t power;  /* main 0x41: bit 6 = powered down */
    uint8_t status; /* main 0x42: bit 6 = HPD, bit 5 = monitor sense */
} rs_tx_status;

static inline int rs_tx_powered_down(const rs_tx_status *s) { return (s->power & 0x40) != 0; }
static inline int rs_tx_hpd(const rs_tx_status *s) { return (s->status & 0x40) != 0; }

/* Reads 0x41 and 0x42 (read pattern R9). */
int rs_tx_read_status(rs_transport *t, rs_tx_status *s);

/* Number of writes in the bring-up (T1 + T2 + T3). */
size_t rs_tx_bringup_len(void);

/* Guard: chip ID 0xF5/0xF6 = 75 11, 0x41 bit 6 set (powered down), HPD high.
 * Then sends T1, T2, T3 in order and stops at the first failed write.
 * Returns RS_ERR_STATE (nothing sent) if the guard fails. */
int rs_tx_bringup(rs_transport *t, size_t *failed_write);

typedef struct {
    unsigned polls, reinits, failures;
    int last_status; /* status of the last bring-up attempt */
} rs_tx_watch;

/* One supervision step: read status; if HPD is high and the chip is powered down
 * (fresh power-up or reset by a hot-plug drop), run rs_tx_bringup().
 * *did_bringup (optional) is set to 1 when a bring-up was attempted. */
int rs_tx_poll(rs_transport *t, rs_tx_watch *w, int *did_bringup);

#endif
