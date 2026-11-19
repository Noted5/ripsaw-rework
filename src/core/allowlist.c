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
    if (id) *id = "not on allowlist";
    return false;
}
