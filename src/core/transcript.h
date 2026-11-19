/* Transcript lines, one per transfer:
 *   OUT ep=0x01 len=5 data=0210010100 status=OK transferred=5
 *   IN ep=0x81 cap=1024 status=OK transferred=1 data=2a
 * Lines starting with '#' are comments (timestamps, notes). */
#ifndef RS_TRANSCRIPT_H
#define RS_TRANSCRIPT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define RS_TR_MAX_DATA 1024

typedef struct {
    bool is_in;
    uint8_t ep;
    size_t len;           /* OUT: packet length; IN: capacity requested */
    int status;           /* rs_status */
    size_t transferred;
    uint8_t data[RS_TR_MAX_DATA];
    size_t data_len;      /* bytes stored in data */
} rs_tr_entry;

void rs_tr_write(FILE *f, const rs_tr_entry *e);
/* Parses one line. Returns 1 for an entry, 0 for a comment/blank line, -1 on error. */
int rs_tr_parse_line(const char *line, rs_tr_entry *e);

#endif
