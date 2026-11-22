/* ripsaw-led-agent: turns the Ripsaw's LED off when the card is plugged in while nothing else uses it.
 *
 * The card always powers up with its LED steady red. This small per-user background program (a
 * LaunchAgent, scripts/install-led-agent.sh) notices when 1532:0D00 appears and then sends the LED
 * "off" preset (batch L2, the driver's own sequence: 0x87/0x89 := 3, then 80=F1 81=00 86=11).
 * Nothing else is sent: one FPGA version read (P1) as a guard, then those writes, all through the
 * allowlisted transport and logged to a transcript like every other tool.
 *
 * If OBS (or ripsawctl) already has the card open, the open fails and the agent leaves the LED alone:
 * the owner sets it. Options: --once (act now if the card is present, then exit), --delay-ms N
 * (wait after the card appears, default 3000, so OBS can claim it first). */
#include <libusb.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "led.h"
#include "ripsaw.h"
#include "transcript.h"
#include "usb.h"

#define POLL_MS 2000u
#define TRANSCRIPT_MAX_BYTES (5ull * 1024 * 1024)

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

__attribute__((format(printf, 1, 2))) static void say(const char *fmt, ...)
{
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    char ts[32];
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tmv);
    printf("%s ", ts);
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    fflush(stdout);
}

static void sleep_ms(unsigned ms)
{
    for (unsigned k = 0; k < ms && !g_stop; k += 100) {
        struct timespec ts = {0, 100 * 1000000L};
        nanosleep(&ts, NULL);
    }
}

static int card_present(libusb_context *ctx)
{
    libusb_device **list = NULL;
    ssize_t n = libusb_get_device_list(ctx, &list);
    int found = 0;
    for (ssize_t i = 0; i < n && !found; i++) {
        struct libusb_device_descriptor dd;
        if (libusb_get_device_descriptor(list[i], &dd) == 0 && dd.idVendor == RS_VID && dd.idProduct == RS_PID) found = 1;
    }
    if (n >= 0) libusb_free_device_list(list, 1);
    return found;
}

/* Returns 0 when the LED was turned off, 1 when the card was busy or absent, -1 on an error. */
static int led_dark(const char *transcript_path)
{
    struct stat st;
    if (stat(transcript_path, &st) == 0 && (unsigned long long)st.st_size >= TRANSCRIPT_MAX_BYTES) rs_tr_rotate(transcript_path, 2);
    FILE *log = fopen(transcript_path, "a");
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

int main(int argc, char **argv)
{
    int once = 0;
    unsigned delay_ms = 3000;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--once") == 0) once = 1;
        else if (strcmp(argv[i], "--delay-ms") == 0 && i + 1 < argc) delay_ms = (unsigned)strtoul(argv[++i], NULL, 10);
        else { fprintf(stderr, "usage: ripsaw-led-agent [--once] [--delay-ms N]\n"); return 2; }
    }
    const char *home = getenv("HOME");
    char dir[1024], tpath[1100];
    snprintf(dir, sizeof dir, "%s/Library/Logs/obs-ripsaw", home ? home : "/tmp");
    mkdir(dir, 0755);
    snprintf(tpath, sizeof tpath, "%s/led-agent-transcript.txt", dir);
    if (once) return led_dark(tpath) < 0 ? 1 : 0;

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
