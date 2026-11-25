/* The "Ripsaw rework" EDID: our own 256-byte EDID, built from docs/protocol-spec.md §3.1
 * (decision 021). No bytes come from the Razer driver. */
#ifndef RS_EDID_H
#define RS_EDID_H
#include <stddef.h>
#include <stdint.h>

/* SHA-256 of the image rs_edid_rework_build() produces. Pinned: changing the EDID means changing
 * this value on purpose (the tests compare the two), and batch E writes only pinned images. */
#define RS_REWORK_EDID_SHA256 "f6237bfcd32601685165eedb2c9b59118ff0387e223ad6e81c4c2d07bc9fa0e2"

typedef enum {
    RS_EDID_UNKNOWN = 0,
    RS_EDID_RAZER = 1,  /* the "Razer Ripsaw" image from the Windows driver (local file, not shipped) */
    RS_EDID_REWORK = 2, /* "Ripsaw rework" */
} rs_edid_kind;

/* Builds the "Ripsaw rework" EDID. Pure and deterministic. */
void rs_edid_rework_build(uint8_t out[256]);

/* Which pinned image this is (SHA-256 of all 256 bytes), or RS_EDID_UNKNOWN. */
rs_edid_kind rs_edid_identify(const uint8_t *edid, size_t len);

/* Short name for logs: "Ripsaw rework", "Razer original", "unknown". */
const char *rs_edid_kind_name(rs_edid_kind k);

#endif
