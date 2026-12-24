/* Platform layer (see platform.h). */
#include "platform.h"

#include <stdlib.h>
#include <string.h>

/* ---- SHA-256 (FIPS 180-4), portable ---- */
static uint32_t ror(uint32_t x, unsigned n) { return (x >> n) | (x << (32u - n)); }

static void sha256_block(uint32_t h[8], const uint8_t *p)
{
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64];
    for (unsigned i = 0; i < 16; i++, p += 4)
        w[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
    for (unsigned i = 16; i < 64; i++) {
        uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
    for (unsigned i = 0; i < 64; i++) {
        uint32_t t1 = k + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        k = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
}

void rs_sha256_hex(const uint8_t *data, size_t len, char out[65])
{
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    size_t full = len / 64;
    for (size_t i = 0; i < full; i++) sha256_block(h, data + 64 * i);
    uint8_t tail[128] = {0};
    size_t rest = len - 64 * full;
    if (rest) memcpy(tail, data + 64 * full, rest);
    tail[rest] = 0x80;
    size_t tn = rest < 56 ? 64 : 128;
    uint64_t bits = (uint64_t)len * 8u;
    for (unsigned i = 0; i < 8; i++) tail[tn - 1 - i] = (uint8_t)(bits >> (8u * i));
    sha256_block(h, tail);
    if (tn == 128) sha256_block(h, tail + 64);
    for (unsigned i = 0; i < 8; i++) snprintf(out + 8 * i, 9, "%08x", (unsigned)h[i]);
}

#ifdef _WIN32
/* ======================================== Windows ======================================== */
#include <fcntl.h>
#include <io.h>
#include <windows.h>

static wchar_t *widen(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = malloc((size_t)n * sizeof *w);
    if (w && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n) != n) { free(w); w = NULL; }
    return w;
}

void rs_plat_stream_thread(void) { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST); }

struct rs_awake { HANDLE h; };

rs_awake *rs_plat_awake_begin(void)
{
    static wchar_t reason[] = L"Ripsaw capture";
    REASON_CONTEXT rc;
    memset(&rc, 0, sizeof rc);
    rc.Version = POWER_REQUEST_CONTEXT_VERSION;
    rc.Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING;
    rc.Reason.SimpleReasonString = reason;
    HANDLE h = PowerCreateRequest(&rc);
    if (h == INVALID_HANDLE_VALUE || h == NULL) return NULL;
    rs_awake *a = malloc(sizeof *a);
    if (!a || !PowerSetRequest(h, PowerRequestSystemRequired)) { CloseHandle(h); free(a); return NULL; }
    a->h = h;
    return a;
}

void rs_plat_awake_end(rs_awake *a)
{
    if (!a) return;
    PowerClearRequest(a->h, PowerRequestSystemRequired);
    CloseHandle(a->h);
    free(a);
}

void rs_plat_log_dir(char *out, size_t cap)
{
    const wchar_t *base = _wgetenv(L"LOCALAPPDATA");
    char b[1024];
    if (!base || WideCharToMultiByte(CP_UTF8, 0, base, -1, b, (int)sizeof b, NULL, NULL) <= 0) snprintf(b, sizeof b, ".");
    for (char *p = b; *p; p++) if (*p == '\\') *p = '/';
    static const char *const sub[] = {"/obs-ripsaw", "/obs-ripsaw/logs"};
    for (unsigned i = 0; i < 2; i++) {
        snprintf(out, cap, "%s%s", b, sub[i]);
        wchar_t *w = widen(out);
        if (w) CreateDirectoryW(w, NULL); /* already there: fine */
        free(w);
    }
}

FILE *rs_plat_fopen(const char *path, const char *mode)
{
    bool plus = strchr(mode, '+') != NULL, app = mode[0] == 'a', wr = mode[0] == 'w';
    DWORD access = (mode[0] == 'r' || plus ? GENERIC_READ : 0u) | (wr || app || plus ? GENERIC_WRITE : 0u);
    DWORD disp = wr ? CREATE_ALWAYS : app ? OPEN_ALWAYS : OPEN_EXISTING;
    wchar_t *w = widen(path);
    if (!w) return NULL;
    HANDLE h = CreateFileW(w, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, disp,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    free(w);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    int fd = _open_osfhandle((intptr_t)h, _O_BINARY | (app ? _O_APPEND : 0) | (access == GENERIC_READ ? _O_RDONLY : 0));
    if (fd < 0) { CloseHandle(h); return NULL; }
    char m[4] = {mode[0], 'b', plus ? '+' : '\0', '\0'};
    FILE *f = _fdopen(fd, m);
    if (!f) { _close(fd); return NULL; }
    if (app) _fseeki64(f, 0, SEEK_END); /* so that ftello reports the file size, as on POSIX */
    return f;
}

int rs_plat_rename(const char *from, const char *to)
{
    wchar_t *a = widen(from), *b = widen(to);
    int r = a && b && MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING) ? 0 : -1;
    free(a);
    free(b);
    return r;
}

int rs_plat_unlink(const char *path)
{
    wchar_t *w = widen(path);
    int r = w && DeleteFileW(w) ? 0 : -1;
    free(w);
    return r;
}

int rs_plat_file_info(const char *path, uint64_t *size, long long *mtime)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    wchar_t *w = widen(path);
    BOOL ok = w && GetFileAttributesExW(w, GetFileExInfoStandard, &d);
    free(w);
    if (!ok || (d.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return -1;
    if (size) *size = (uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow;
    if (mtime) {
        uint64_t t = (uint64_t)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime;
        *mtime = (long long)(t / 10000000u) - 11644473600ll; /* 100 ns since 1601 -> s since 1970 */
    }
    return 0;
}

int rs_plat_list_dir(const char *dir, void (*fn)(void *ctx, const char *name), void *ctx)
{
    char pat[2048];
    int n = snprintf(pat, sizeof pat, "%s/*", dir);
    if (n < 0 || (size_t)n >= sizeof pat) return -1;
    wchar_t *w = widen(pat);
    if (!w) return -1;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(w, &fd);
    free(w);
    if (h == INVALID_HANDLE_VALUE) return -1;
    do {
        char name[1024];
        if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, (int)sizeof name, NULL, NULL) > 0) fn(ctx, name);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return 0;
}

#else
/* ===================================== macOS and Linux ===================================== */
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __APPLE__
#include <IOKit/pwr_mgt/IOPMLib.h>
#include <pthread.h>

void rs_plat_stream_thread(void) { pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0); }

struct rs_awake { IOPMAssertionID id; };

rs_awake *rs_plat_awake_begin(void)
{
    rs_awake *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleSystemSleep, kIOPMAssertionLevelOn,
                                CFSTR("Ripsaw capture"), &a->id);
    if (!a->id) { free(a); return NULL; }
    return a;
}

void rs_plat_awake_end(rs_awake *a)
{
    if (!a) return;
    IOPMAssertionRelease(a->id);
    free(a);
}

void rs_plat_log_dir(char *out, size_t cap)
{
    const char *home = getenv("HOME");
    snprintf(out, cap, "%s/Library/Logs/obs-ripsaw", home ? home : "/tmp");
    mkdir(out, 0755);
}
#else
void rs_plat_stream_thread(void) {}
rs_awake *rs_plat_awake_begin(void) { return NULL; }
void rs_plat_awake_end(rs_awake *a) { (void)a; }

void rs_plat_log_dir(char *out, size_t cap)
{
    const char *state = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
    if (state && *state) snprintf(out, cap, "%s/obs-ripsaw", state);
    else snprintf(out, cap, "%s/.local/state/obs-ripsaw", home ? home : "/tmp");
    for (char *p = out + 1; *p; p++) /* parents too */
        if (*p == '/') { *p = '\0'; mkdir(out, 0755); *p = '/'; }
    mkdir(out, 0755);
}
#endif

FILE *rs_plat_fopen(const char *path, const char *mode) { return fopen(path, mode); }
int rs_plat_rename(const char *from, const char *to) { return rename(from, to) == 0 ? 0 : -1; }
int rs_plat_unlink(const char *path) { return unlink(path) == 0 ? 0 : -1; }

int rs_plat_file_info(const char *path, uint64_t *size, long long *mtime)
{
    struct stat st;
    if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
    if (size) *size = (uint64_t)st.st_size;
    if (mtime) *mtime = (long long)st.st_mtime;
    return 0;
}

int rs_plat_list_dir(const char *dir, void (*fn)(void *ctx, const char *name), void *ctx)
{
    DIR *d = opendir(dir);
    if (!d) return -1;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) fn(ctx, e->d_name);
    closedir(d);
    return 0;
}
#endif
