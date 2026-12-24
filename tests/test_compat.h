/* Small test helpers for what POSIX and Windows do differently (temp folder, setenv). */
#ifndef RS_TEST_COMPAT_H
#define RS_TEST_COMPAT_H
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#include <timeapi.h>
#define test_mkdir(p) _mkdir(p)
static inline int test_setenv(const char *k, const char *v) { return _putenv_s(k, v); }
static inline int test_unsetenv(const char *k) { return _putenv_s(k, ""); }
#else
#define test_mkdir(p) mkdir(p, 0700)
static inline int test_setenv(const char *k, const char *v) { return setenv(k, v, 1); }
static inline int test_unsetenv(const char *k) { return unsetenv(k); }
#endif

/* Sleeps of a few ms: Windows rounds them up to about 15.6 ms unless asked for 1 ms (OBS asks too). */
static inline void test_fine_timer(void)
{
#ifdef _WIN32
    timeBeginPeriod(1);
#endif
}

static inline const char *test_tmp(void)
{
#ifdef _WIN32
    const char *t = getenv("TEMP");
    return t ? t : ".";
#else
    return "/tmp";
#endif
}

/* Makes a fresh folder <tmp>/<name>-<pid>-<n>. */
static inline int test_make_dir(char *out, size_t cap, const char *name)
{
    for (int n = 0; n < 100; n++) {
        snprintf(out, cap, "%s/%s-%d-%d", test_tmp(), name, (int)getpid(), n);
        if (test_mkdir(out) == 0) return 0;
    }
    return -1;
}
#endif
