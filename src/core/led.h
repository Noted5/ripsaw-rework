/* Card LED: FPGA PWM registers 0x80-0x89 (batch L2, docs/batches/L2-led.md).
 * Only the Windows driver's own preset sequences are used, written down in our own
 * words as (register, value) steps. */
#ifndef RS_LED_H
#define RS_LED_H
#include <stddef.h>
#include <stdint.h>

#include "transport.h"

typedef enum {
    RS_LED_OFF = 0,
    RS_LED_BOTH,       /* both channels steady 100 */
    RS_LED_C1,         /* channel 1 steady 100 */
    RS_LED_C2,         /* channel 2 steady 100 */
    RS_LED_C1_BLINK,   /* channel 1 blink 200 ms (0 / 70) */
    RS_LED_C1_FAST,    /* channel 1 blink 50 ms (0 / 70) */
    RS_LED_C2_SLOW,    /* channel 2 off 500 ms / on 1000 ms (driver's no-signal start pattern) */
    RS_LED_C2_FAST,    /* channel 2 blink 50 ms (0 / 100) */
    RS_LED_ALT,        /* 4 steps alternating channel 1 / channel 2 */
    RS_LED_C1_BREATHE, /* channel 1 ramp 0 -> 70 -> 0, 1 s each way */
    RS_LED_C2_BREATHE, /* channel 2 ramp 0 -> 100 -> 0, 1 s each way */
    RS_LED_COUNT
} rs_led_preset;

typedef struct {
    uint8_t reg, val;
} rs_led_step;

const char *rs_led_name(rs_led_preset p);
int rs_led_from_name(const char *name); /* -1 if unknown */
/* The preset's writes, in order. */
const rs_led_step *rs_led_steps(rs_led_preset p, size_t *count);
/* True if (reg, val) occurs in the init or in any preset (allowlist rule L2). */
int rs_led_pair_allowed(uint8_t reg, uint8_t val);

/* Writes 0x87 := 3, 0x89 := 3 (driver's HardwareInit PWM mode). */
int rs_led_init(rs_transport *t);
/* Writes one preset. Stops at the first failed write. */
int rs_led_apply(rs_transport *t, rs_led_preset p);
/* Reads FPGA 0x80-0x89 into out[10] (R12). */
int rs_led_read(rs_transport *t, uint8_t out[10]);
#endif
