/* Byte-exact allowlist. Keep in sync with docs/write-allowlist.md. */
#include "allowlist.h"

#include <string.h>

typedef struct {
    const char *id;
    uint8_t ep;
    uint8_t len;
    uint8_t bytes[16];
} rs_allow_entry;

static const rs_allow_entry ALLOW[] = {
    /* P1: FPGA (I2C 0x20) register 0x00 version read, opcode 0x02. */
    {"P1", 0x01, 5, {0x02, 0x10, 0x01, 0x01, 0x00}},
    /* P2: ADV7604 IO map (I2C 0x40) register 0xFB read (reset default 0x68). */
    {"P2", 0x01, 5, {0x02, 0x20, 0x01, 0x01, 0xFB}},
    /* P3a-f: PCA9539A (I2C 0xE8) register reads: input 0/1, output 2/3, config 6/7. */
    {"P3a", 0x01, 5, {0x02, 0x74, 0x01, 0x01, 0x00}},
    {"P3b", 0x01, 5, {0x02, 0x74, 0x01, 0x01, 0x01}},
    {"P3c", 0x01, 5, {0x02, 0x74, 0x01, 0x01, 0x02}},
    {"P3d", 0x01, 5, {0x02, 0x74, 0x01, 0x01, 0x03}},
    {"P3e", 0x01, 5, {0x02, 0x74, 0x01, 0x01, 0x06}},
    {"P3f", 0x01, 5, {0x02, 0x74, 0x01, 0x01, 0x07}},
    /* W1, W2: PCA9539A output port 0 := 0x33, then 0x32 (ADV7604 reset release,
     * as in the driver's constructor). Approved by the user 2026-11-19. */
    {"W1", 0x01, 5, {0x01, 0x74, 0x01, 0x02, 0x33}},
    {"W2", 0x01, 5, {0x01, 0x74, 0x01, 0x02, 0x32}}, /* also W4 (pin 6 := 0) */
    /* W3, W5: PCA9539A output port 0 := 0x72 (pin 6 := 1), ADV7604 reset pulse
     * as in TVAPP_MainReset. Approved by the user 2026-11-19. */
    {"W3/W5", 0x01, 5, {0x01, 0x74, 0x01, 0x02, 0x72}},
};

bool rs_allowlist_check(uint8_t ep, const uint8_t *pkt, size_t len, const char **id)
{
    if (pkt == NULL) {
        if (id) *id = "null packet";
        return false;
    }
    for (size_t i = 0; i < sizeof ALLOW / sizeof ALLOW[0]; i++) {
        const rs_allow_entry *a = &ALLOW[i];
        if (a->ep == ep && a->len == len && memcmp(a->bytes, pkt, len) == 0) {
            if (id) *id = a->id;
            return true;
        }
    }
    /* Read patterns (decision 004): single-byte register reads, opcode 0x02,
     * of the ADV7604 IO (0x40), HDMI (0x68), repeater (0x64) and EDID (0x6C) maps. */
    static const struct { const char *id; uint8_t addr7; } READ_PATTERN[] = {
        {"R1", 0x20},
        {"R2", 0x34},
        {"R3", 0x32}, /* repeater/KSV map 0x64 (IO 0xF9 = 0x64 on the card) */
        {"R4", 0x36}, /* EDID map 0x6C (IO 0xFA = 0x6C on the card) */
    };
    if (ep == 0x01 && len == 5 && pkt[0] == 0x02 && pkt[2] == 0x01 && pkt[3] == 0x01) {
        for (size_t i = 0; i < sizeof READ_PATTERN / sizeof READ_PATTERN[0]; i++) {
            if (pkt[1] == READ_PATTERN[i].addr7) {
                if (id) *id = READ_PATTERN[i].id;
                return true;
            }
        }
    }
    if (id) *id = "not on allowlist";
    return false;
}
