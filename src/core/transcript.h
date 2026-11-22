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

/* Rotation (2026-11-22): renames path to its numbered parts, newest first: "x.txt" -> "x.1.txt",
 * "x.1.txt" -> "x.2.txt" ... up to `keep` parts (the oldest beyond that is deleted). The caller then
 * opens a fresh file at path. Returns 0 on success, -1 if path could not be renamed. */
int rs_tr_rotate(const char *path, unsigned keep);
/* Name of part n (n >= 1) of path: "x.txt" -> "x.<n>.txt" (other names: "<path>.<n>"). */
void rs_tr_part_name(const char *path, unsigned n, char *out, size_t cap);
/* Deletes regular files in dir whose names start with prefix and end in ".txt" and that were last
 * modified more than max_age_s before now. Returns the number deleted, -1 if dir cannot be read. */
int rs_tr_cleanup(const char *dir, const char *prefix, long long max_age_s, long long now);

#endif
