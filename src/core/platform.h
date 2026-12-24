/* Everything that differs between macOS, Windows and Linux (decision 023). The rest of the core is
 * plain C17 plus POSIX threads and clocks (on Windows: MinGW-w64 with winpthreads).
 * All paths are UTF-8 on every platform. */
#ifndef RS_PLATFORM_H
#define RS_PLATFORM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* SHA-256 as 64 lower-case hex digits plus NUL (used to pin the approved EDID images). */
void rs_sha256_hex(const uint8_t *data, size_t len, char out[65]);

/* Raises the calling thread's priority for the USB stream (macOS: QoS user-interactive, Windows:
 * highest non-realtime priority, elsewhere: nothing). */
void rs_plat_stream_thread(void);

/* Keeps the computer from sleeping on its own while capturing. NULL if it could not be set (capture
 * still works); rs_plat_awake_end(NULL) is fine. */
typedef struct rs_awake rs_awake;
rs_awake *rs_plat_awake_begin(void);
void rs_plat_awake_end(rs_awake *a);

/* The per-user log folder of the plugin and the LED helper, created if missing:
 * macOS ~/Library/Logs/obs-ripsaw, Windows %LOCALAPPDATA%\obs-ripsaw\logs, else
 * $XDG_STATE_HOME/obs-ripsaw or ~/.local/state/obs-ripsaw. Written with '/' separators. */
void rs_plat_log_dir(char *out, size_t cap);

/* File helpers. On Windows they take UTF-8 paths, write '\n' unchanged, and open files so that they
 * can still be renamed while open (the transcript rotation relies on it, as on POSIX). */
FILE *rs_plat_fopen(const char *path, const char *mode);
int rs_plat_rename(const char *from, const char *to); /* replaces `to` */
int rs_plat_unlink(const char *path);
/* 0 and size/mtime (seconds since 1970) for an existing regular file (links are not followed). */
int rs_plat_file_info(const char *path, uint64_t *size, long long *mtime);
/* Calls fn for each entry name in dir. Returns -1 if dir cannot be read. */
int rs_plat_list_dir(const char *dir, void (*fn)(void *ctx, const char *name), void *ctx);

#endif
