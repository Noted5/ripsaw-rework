/* Batch G2/G3 tables (see batch_g.c). */
#ifndef RS_BATCH_G_H
#define RS_BATCH_G_H
#include <stddef.h>
#include <stdint.h>

extern const uint8_t RS_BATCH_G2[][2];
extern const size_t RS_BATCH_G2_COUNT;

/* Batch G3: the four volume register pairs set to 0x00 (the Windows effective value). */
extern const uint8_t RS_BATCH_G3[][2];
extern const size_t RS_BATCH_G3_COUNT;

#endif
