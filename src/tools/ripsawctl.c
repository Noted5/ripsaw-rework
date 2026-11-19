/* ripsawctl: command-line tool for the Razer Ripsaw (1532:0D00).
 *   ripsawctl list    find the card, print identity and speed, test that interface 0 can be claimed
 *   ripsawctl probe   read the FPGA version (allowlist entry P1) and nothing else
 * Every run writes a transcript to captures/transcripts/ (or --transcript FILE). */
#include <libusb.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "ripsaw.h"
#include "usb.h"

static const char *speed_name(int s)
{
    switch (s) {
    case LIBUSB_SPEED_HIGH: return "high speed (480 Mb/s)";
    case LIBUSB_SPEED_SUPER: return "SuperSpeed (5 Gb/s)";
    case LIBUSB_SPEED_SUPER_PLUS: return "SuperSpeed+ (10 Gb/s)";
    case LIBUSB_SPEED_FULL: return "full speed (12 Mb/s)";
    default: return "unknown";
    }
}

static int usage(void)
{
    fprintf(stderr, "usage: ripsawctl [--transcript FILE] list|probe\n");
    return 2;
}

int main(int argc, char **argv)
{
    const char *tpath = NULL, *cmd = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--transcript") == 0 && i + 1 < argc) tpath = argv[++i];
        else if (!cmd) cmd = argv[i];
        else return usage();
    }
    if (!cmd || (strcmp(cmd, "list") != 0 && strcmp(cmd, "probe") != 0)) return usage();

    char defpath[256];
    if (!tpath) {
        time_t now = time(NULL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        char stamp[32];
        strftime(stamp, sizeof stamp, "%Y-%m-%d-%H%M%S", &tmv);
        snprintf(defpath, sizeof defpath, "captures/transcripts/%s-%s.txt", stamp, cmd);
        tpath = defpath;
    }
    FILE *log = fopen(tpath, "a");
    if (!log) { perror(tpath); return 1; }
    fprintf(log, "# ripsawctl %s\n", cmd);

    rs_usb_info info;
    memset(&info, 0, sizeof info);
    int st = 0;
    const char *detail = "";
    rs_transport *t = rs_usb_open(log, &info, &st, &detail);
    if (!t) {
        fprintf(stderr, "open/claim failed: %s (%s)\n", rs_status_name(st), detail);
        fprintf(log, "# open/claim failed: %s (%s)\n", rs_status_name(st), detail);
        fclose(log);
        return 1;
    }
    printf("Razer Ripsaw 1532:0D00  serial %s  bcdDevice 0x%04x  bus %u addr %u\n",
           info.serial[0] ? info.serial : "?", info.bcd_device, info.bus, info.address);
    printf("link: %s%s\n", speed_name(info.speed),
           info.speed == LIBUSB_SPEED_SUPER || info.speed == LIBUSB_SPEED_SUPER_PLUS ? "" : "  << WARNING: not SuperSpeed");
    printf("interface 0: claimed OK\n");

    int rc = 0;
    if (strcmp(cmd, "probe") == 0) {
        uint8_t v = 0;
        int r = rs_fpga_read_version(t, &v);
        if (r == RS_OK) printf("FPGA version (I2C 0x20 reg 0x00): 0x%02X\n", v);
        else { printf("FPGA version read failed: %s\n", rs_status_name(r)); rc = 1; }
    }
    t->close(t);
    fclose(log);
    printf("transcript: %s\n", tpath);
    return rc;
}
