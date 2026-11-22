/* Card LED presets (batch L2). See led.h and docs/batches/L2-led.md. */
#include "led.h"

#include <string.h>

#include "ripsaw.h"

#define S(r, v) {0x##r, 0x##v}

static const rs_led_step INIT[] = {S(87, 03), S(89, 03)};

static const rs_led_step P_OFF[] = {S(80, F1), S(81, 00), S(86, 11)};
static const rs_led_step P_BOTH[] = {S(80, 31), S(81, 64), S(86, 11)};
static const rs_led_step P_C1[] = {S(80, 11), S(81, 64), S(86, 11)};
static const rs_led_step P_C2[] = {S(80, 21), S(81, 64), S(86, 11)};
static const rs_led_step P_C1_BLINK[] = {S(80, 12), S(81, 00), S(83, 00), S(84, C8), S(86, 21),
                                         S(80, 12), S(81, 46), S(83, 00), S(84, C8), S(86, 22)};
static const rs_led_step P_C1_FAST[] = {S(80, 12), S(81, 00), S(83, 00), S(84, 32), S(86, 21),
                                        S(80, 12), S(81, 46), S(83, 00), S(84, 32), S(86, 22)};
static const rs_led_step P_C2_SLOW[] = {S(80, 22), S(81, 00), S(83, 01), S(84, F4), S(86, 21),
                                        S(80, 22), S(81, 64), S(83, 03), S(84, E8), S(86, 22)};
static const rs_led_step P_C2_FAST[] = {S(80, 22), S(81, 00), S(83, 00), S(84, 32), S(86, 21),
                                        S(80, 22), S(81, 64), S(83, 00), S(84, 32), S(86, 22)};
static const rs_led_step P_ALT[] = {S(80, 12), S(81, 00), S(83, 01), S(84, F4), S(86, 41),
                                    S(80, 12), S(81, 1E), S(83, 00), S(84, C8), S(86, 42),
                                    S(80, 22), S(81, 00), S(83, 01), S(84, F4), S(86, 43),
                                    S(80, 22), S(81, 64), S(83, 00), S(84, C8), S(86, 44)};
static const rs_led_step P_C1_BREATHE[] = {S(80, 13), S(81, 00), S(82, 46), S(83, 03), S(84, E8), S(85, 02), S(86, 21),
                                           S(80, 13), S(81, 46), S(82, 00), S(83, 03), S(84, E8), S(85, 02), S(86, 22)};
static const rs_led_step P_C2_BREATHE[] = {S(80, 23), S(81, 00), S(82, 64), S(83, 03), S(84, E8), S(85, 02), S(86, 21),
                                           S(80, 23), S(81, 64), S(82, 00), S(83, 03), S(84, E8), S(85, 02), S(86, 22)};

#define N(a) (sizeof(a) / sizeof((a)[0]))
static const struct {
    const char *name;
    const rs_led_step *steps;
    size_t n;
} PRESETS[RS_LED_COUNT] = {
    [RS_LED_OFF] = {"off", P_OFF, N(P_OFF)},
    [RS_LED_BOTH] = {"both", P_BOTH, N(P_BOTH)},
    [RS_LED_C1] = {"c1", P_C1, N(P_C1)},
    [RS_LED_C2] = {"c2", P_C2, N(P_C2)},
    [RS_LED_C1_BLINK] = {"c1blink", P_C1_BLINK, N(P_C1_BLINK)},
    [RS_LED_C1_FAST] = {"c1fast", P_C1_FAST, N(P_C1_FAST)},
    [RS_LED_C2_SLOW] = {"c2slow", P_C2_SLOW, N(P_C2_SLOW)},
    [RS_LED_C2_FAST] = {"c2fast", P_C2_FAST, N(P_C2_FAST)},
    [RS_LED_ALT] = {"alt", P_ALT, N(P_ALT)},
    [RS_LED_C1_BREATHE] = {"c1breathe", P_C1_BREATHE, N(P_C1_BREATHE)},
    [RS_LED_C2_BREATHE] = {"c2breathe", P_C2_BREATHE, N(P_C2_BREATHE)},
};

const char *rs_led_name(rs_led_preset p)
{
    return (unsigned)p < RS_LED_COUNT ? PRESETS[p].name : "?";
}

int rs_led_from_name(const char *name)
{
    for (int i = 0; i < RS_LED_COUNT; i++)
        if (name && strcmp(name, PRESETS[i].name) == 0) return i;
    return -1;
}

const rs_led_step *rs_led_steps(rs_led_preset p, size_t *count)
{
    if ((unsigned)p >= RS_LED_COUNT) {
        if (count) *count = 0;
        return NULL;
    }
    if (count) *count = PRESETS[p].n;
    return PRESETS[p].steps;
}

int rs_led_pair_allowed(uint8_t reg, uint8_t val)
{
    for (size_t i = 0; i < N(INIT); i++)
        if (INIT[i].reg == reg && INIT[i].val == val) return 1;
    for (int p = 0; p < RS_LED_COUNT; p++)
        for (size_t i = 0; i < PRESETS[p].n; i++)
            if (PRESETS[p].steps[i].reg == reg && PRESETS[p].steps[i].val == val) return 1;
    return 0;
}

static int write_steps(rs_transport *t, const rs_led_step *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int r = rs_i2c_write8(t, RS_FPGA_I2C_ADDR, s[i].reg, s[i].val);
        if (r != 0) return r;
    }
    return 0;
}

int rs_led_init(rs_transport *t)
{
    return write_steps(t, INIT, N(INIT));
}

int rs_led_apply(rs_transport *t, rs_led_preset p)
{
    if ((unsigned)p >= RS_LED_COUNT) return -1;
    return write_steps(t, PRESETS[p].steps, PRESETS[p].n);
}

uint8_t rs_led_scale(uint8_t reg, uint8_t val, unsigned pct)
{
    if (pct > 100) pct = 100;
    if (reg != 0x81 && reg != 0x82) return val;
    return (uint8_t)((val * pct + 50u) / 100u);
}

int rs_led_apply_level(rs_transport *t, rs_led_preset p, unsigned pct)
{
    if ((unsigned)p >= RS_LED_COUNT) return -1;
    for (size_t i = 0; i < PRESETS[p].n; i++) {
        const rs_led_step *st = &PRESETS[p].steps[i];
        int r = rs_i2c_write8(t, RS_FPGA_I2C_ADDR, st->reg, rs_led_scale(st->reg, st->val, pct));
        if (r != 0) return r;
    }
    return 0;
}

int rs_led_read(rs_transport *t, uint8_t out[10])
{
    for (uint8_t i = 0; i < 10; i++) {
        int r = rs_i2c_read8(t, RS_FPGA_I2C_ADDR, (uint8_t)(0x80 + i), &out[i]);
        if (r != 0) return r;
    }
    return 0;
}

rs_led_preset rs_led_choose(rs_led_state st, unsigned height, int activity)
{
    switch (st) {
    case RS_LEDSTATE_STOPPED: return RS_LED_C1;
    case RS_LEDSTATE_WAITING: return RS_LED_C2_SLOW;
    case RS_LEDSTATE_PROTECTED: return RS_LED_C1_BLINK;
    case RS_LEDSTATE_CAPTURING: break;
    }
    int rec = (activity & RS_ACT_RECORDING) != 0, str = (activity & RS_ACT_STREAMING) != 0;
    if (rec && str) return RS_LED_ALT;
    if (rec) return RS_LED_C1_BREATHE;
    if (str) return RS_LED_C1_FAST;
    return height >= 1080 ? RS_LED_C2 : RS_LED_BOTH;
}
