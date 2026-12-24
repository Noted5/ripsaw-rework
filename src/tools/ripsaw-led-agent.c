/* ripsaw-led-agent: turns the Ripsaw's LED off when the card is plugged in while nothing else uses it.
 *
 * The card always powers up with its LED steady red. This small per-user background program (macOS: a
 * LaunchAgent, scripts/install-led-agent.sh; Windows: started at sign-in by the installer, without a
 * window) notices when 1532:0D00 appears and then sends the LED
 * "off" preset (batch L2, the driver's own sequence: 0x87/0x89 := 3, then 80=F1 81=00 86=11).
 * Nothing else is sent: one FPGA version read (P1) as a guard, then those writes, all through the
 * allowlisted transport and logged to a transcript like every other tool.
 *
 * If OBS (or ripsawctl) already has the card open, the open fails and the agent leaves the LED alone:
 * the owner sets it. Options: --once (act now if the card is present, then exit), --delay-ms N
 * (wait after the card appears, default 3000, so OBS can claim it first). Windows only: --stop (ends the
 * running copy; the installer uses it). */
#include <libusb.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "led.h"
#include "platform.h"
#include "ripsaw.h"
#include "transcript.h"
#include "usb.h"
#ifdef _WIN32
#include <windows.h>
#include <cfgmgr32.h>
#endif

#define POLL_MS 2000u
#define TRANSCRIPT_MAX_BYTES (5ull * 1024 * 1024)
#ifdef _WIN32
#define LOG_MAX_BYTES (1024u * 1024)
#define STOP_EVENT L"Local\\ripsaw-led-agent-stop"
#define RUN_MUTEX L"Local\\ripsaw-led-agent"
static HANDLE g_stop_event; /* set by another copy started with --stop */
#endif

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

__attribute__((format(printf, 1, 2))) static void say(const char *fmt, ...)
{
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    char ts[32];
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tmv);
    FILE *out = stdout;
#ifdef _WIN32 /* no window, so no output: write led-agent.log (launchd does that on macOS) */
    char path[1100];
    rs_plat_log_dir(path, sizeof path - 20);
    strcat(path, "/led-agent.log");
    uint64_t size = 0;
    out = rs_plat_fopen(path, rs_plat_file_info(path, &size, NULL) == 0 && size > LOG_MAX_BYTES ? "w" : "a");
    if (!out) return;
#endif
    fprintf(out, "%s ", ts);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(out, fmt, ap);
    va_end(ap);
    fprintf(out, "\n");
    if (out == stdout) fflush(out);
    else fclose(out);
}

static void sleep_ms(unsigned ms)
{
#ifdef _WIN32
    if (g_stop_event && WaitForSingleObject(g_stop_event, ms) == WAIT_OBJECT_0) g_stop = 1;
#else
    for (unsigned k = 0; k < ms && !g_stop; k += 100) {
        struct timespec ts = {0, 100 * 1000000L};
        nanosleep(&ts, NULL);
    }
#endif
}

static int card_present(libusb_context *ctx)
{
#ifdef _WIN32 /* ask Windows for this one device: libusb would look through every USB device each time */
    (void)ctx;
    static wchar_t id[] = L"USB\\VID_1532&PID_0D00";
    wchar_t found[512] = L"";
    return CM_Get_Device_ID_ListW(id, found, 512, CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT) == CR_SUCCESS &&
           found[0] != 0;
#else
    libusb_device **list = NULL;
    ssize_t n = libusb_get_device_list(ctx, &list);
    int found = 0;
    for (ssize_t i = 0; i < n && !found; i++) {
        struct libusb_device_descriptor dd;
        if (libusb_get_device_descriptor(list[i], &dd) == 0 && dd.idVendor == RS_VID && dd.idProduct == RS_PID) found = 1;
    }
    if (n >= 0) libusb_free_device_list(list, 1);
    return found;
#endif
}

/* Returns 0 when the LED was turned off, 1 when the card was busy or absent, -1 on an error. */
static int led_dark(const char *transcript_path)
{
    uint64_t size = 0;
    if (rs_plat_file_info(transcript_path, &size, NULL) == 0 && size >= TRANSCRIPT_MAX_BYTES) rs_tr_rotate(transcript_path, 2);
    FILE *log = rs_plat_fopen(transcript_path, "a");
    if (!log) { say("cannot open the transcript %s", transcript_path); return -1; }
    int status = 0;
    const char *detail = NULL;
    rs_usb_info info;
    rs_transport *t = rs_usb_open(log, &info, &status, &detail);
    if (!t) {
        fclose(log);
        if (status == RS_ERR_NO_DEVICE) return 1;
        say("card not available (%s): another program (OBS?) has it, LED left alone", detail ? detail : "?");
        return 1;
    }
    uint8_t ver = 0;
    int r = rs_fpga_read_version(t, &ver);
    if (r == RS_OK && ver != 0x64) r = RS_ERR_STATE;
    if (r == RS_OK) r = rs_led_init(t);
    if (r == RS_OK) r = rs_led_apply(t, RS_LED_OFF);
    t->close(t);
    fclose(log);
    if (r != RS_OK) { say("LED off failed: %s", rs_status_name(r)); return -1; }
    say("card plugged in: LED turned off");
    return 0;
}

#ifdef _WIN32
/* Asks the running copy to stop and waits until it has. 0 = none is running (any more). */
static int stop_running(void)
{
    HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, STOP_EVENT), run = OpenMutexW(SYNCHRONIZE, FALSE, RUN_MUTEX);
    int ret = 0;
    if (ev && run) {
        SetEvent(ev);
        if (WaitForSingleObject(run, 15000) == WAIT_TIMEOUT) ret = 1;
    }
    if (ev) CloseHandle(ev);
    if (run) CloseHandle(run);
    return ret;
}
#endif

int main(int argc, char **argv)
{
    int once = 0;
    unsigned delay_ms = 3000;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--once") == 0) once = 1;
        else if (strcmp(argv[i], "--delay-ms") == 0 && i + 1 < argc) delay_ms = (unsigned)strtoul(argv[++i], NULL, 10);
#ifdef _WIN32
        else if (strcmp(argv[i], "--stop") == 0) return stop_running();
#endif
        else { fprintf(stderr, "usage: ripsaw-led-agent [--once] [--delay-ms N]\n"); return 2; }
    }
    char dir[1024], tpath[1100];
    rs_plat_log_dir(dir, sizeof dir);
    snprintf(tpath, sizeof tpath, "%s/led-agent-transcript.txt", dir);
    if (once) return led_dark(tpath) < 0 ? 1 : 0;

#ifdef _WIN32 /* one copy per user session; the mutex is released when the program ends */
    HANDLE run = CreateMutexW(NULL, TRUE, RUN_MUTEX);
    if (!run || GetLastError() == ERROR_ALREADY_EXISTS) { say("already running"); return 0; }
    g_stop_event = CreateEventW(NULL, TRUE, FALSE, STOP_EVENT);
    if (!g_stop_event) { say("cannot create the stop event"); return 1; }
#endif
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    libusb_context *ctx = NULL;
    if (libusb_init_context(&ctx, NULL, 0) != 0) { say("libusb init failed"); return 1; }
    say("watching for the Ripsaw (1532:0D00)");
    int was_present = 0;
    while (!g_stop) {
        int present = card_present(ctx);
        if (present && !was_present) {
            sleep_ms(delay_ms); /* let OBS claim the card first if it is running */
            if (!g_stop && card_present(ctx)) led_dark(tpath);
        }
        was_present = present;
        sleep_ms(POLL_MS);
    }
    libusb_exit(ctx);
    say("stopped");
    return 0;
}
