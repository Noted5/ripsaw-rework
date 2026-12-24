/* Small test helpers for what POSIX and Windows do differently (temp folder, setenv). */
#ifndef RS_TEST_COMPAT_H
#define RS_TEST_COMPAT_H
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#define test_mkdir(p) _mkdir(p)
static inline int test_setenv(const char *k, const char *v) { return _putenv_s(k, v); }
static inline int test_unsetenv(const char *k) { return _putenv_s(k, ""); }
#else
#define test_mkdir(p) mkdir(p, 0700)
static inline int test_setenv(const char *k, const char *v) { return setenv(k, v, 1); }
static inline int test_unsetenv(const char *k) { return unsetenv(k); }
#endif

/* A sleep of a few ms that really takes a few ms. MinGW's nanosleep checks itself against GetTickCount64,
 * which moves in 15.6 ms steps even after timeBeginPeriod(1), so 2 ms would become about 15 ms. */
static inline void test_sleep_ms(unsigned ms)
{
#ifdef _WIN32
    HANDLE t = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    LARGE_INTEGER due;
    due.QuadPart = -10000ll * (long long)ms; /* 100 ns units, negative = from now */
    if (t && SetWaitableTimer(t, &due, 0, NULL, NULL, FALSE)) WaitForSingleObject(t, INFINITE);
    else Sleep(ms);
    if (t) CloseHandle(t);
#else
    struct timespec ts = {(time_t)(ms / 1000), (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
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
