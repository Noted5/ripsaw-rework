/* Byte-exact allowlist for host-to-device packets (docs/write-allowlist.md). */
#ifndef RS_ALLOWLIST_H
#define RS_ALLOWLIST_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Returns true if (ep, pkt) matches an allowed entry; *id gets its ID.
 * Returns false otherwise; *id gets a short reason. */
bool rs_allowlist_check(uint8_t ep, const uint8_t *pkt, size_t len, const char **id);

/* Registers the verified 256-byte EDID image that batch E may write into the
 * ADV7604 EDID RAM (map 0x6C). Without an image, EDID RAM writes are refused.
 * Pass NULL to clear. The caller must have checked the image (SHA-256 pin). */
void rs_allowlist_set_edid(const uint8_t *image256);

#endif
