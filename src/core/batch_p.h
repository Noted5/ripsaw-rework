/* Batch P operation table (see batch_p.c). */
#ifndef RS_BATCH_P_H
#define RS_BATCH_P_H
#include "batch.h"

extern const rs_rmw RS_BATCH_P[];
extern const size_t RS_BATCH_P_COUNT;

#include <stdint.h>

extern const rs_regval RS_BATCH_P_EXPECTED_INIT[];
extern const size_t RS_BATCH_P_EXPECTED_INIT_COUNT;
extern const uint8_t RS_BATCH_P_APPROVED[][5];
extern const size_t RS_BATCH_P_APPROVED_COUNT;

#endif
