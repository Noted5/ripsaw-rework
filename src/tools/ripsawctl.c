/* ripsawctl: command-line tool for the Razer Ripsaw (1532:0D00).
 *   ripsawctl list    find the card, print identity and speed, test that interface 0 can be claimed
 *   ripsawctl probe   read the FPGA version (P1) and the ADV7604 id register (P2), nothing else
 *   ripsawctl release   release the ADV7604 reset (W1/W2, guarded), then read its id register
 *   ripsawctl rxreset   pulse the ADV7604 reset (W3-W5, guarded), wait 50 ms, read its id register
 *   ripsawctl rxstatus  read-only ADV7604 status (power, TMDS, cable, HDMI mode, size)
 *   ripsawctl i2cget ADDR REG   one-byte I2C read (hex); refused unless on the allowlist
 * Every run writes a transcript to captures/transcripts/ (or --transcript FILE). */
#include <libusb.h>
#include <stdio.h>
#include <stdlib.h>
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
    fprintf(stderr, "usage: ripsawctl [--transcript FILE] list|probe|release|rxreset|rxstatus|i2cget ADDR REG\n");
    return 2;
}

int main(int argc, char **argv)
{
    const char *tpath = NULL, *cmd = NULL, *args[2] = {NULL, NULL};
    int nargs = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--transcript") == 0 && i + 1 < argc) tpath = argv[++i];
        else if (!cmd) cmd = argv[i];
        else if (nargs < 2) args[nargs++] = argv[i];
        else return usage();
    }
    if (!cmd) return usage();
    int is_get = strcmp(cmd, "i2cget") == 0;
    int is_release = strcmp(cmd, "release") == 0;
    int is_rxreset = strcmp(cmd, "rxreset") == 0;
    int is_rxstatus = strcmp(cmd, "rxstatus") == 0;
    if (strcmp(cmd, "list") != 0 && strcmp(cmd, "probe") != 0 && !is_get && !is_release && !is_rxreset &&
        !is_rxstatus)
        return usage();
    unsigned long gaddr = 0, greg = 0;
    if (is_get) {
        char *e1 = NULL, *e2 = NULL;
        if (nargs != 2) return usage();
        gaddr = strtoul(args[0], &e1, 16);
        greg = strtoul(args[1], &e2, 16);
        if (*e1 || *e2 || gaddr > 0xff || greg > 0xff) return usage();
    } else if (nargs) return usage();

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
        if (rc == 0) {
            uint8_t id = 0;
            r = rs_adv7604_read_id(t, &id);
            if (r == RS_OK)
                printf("ADV7604 IO reg 0xFB: 0x%02X (%s)\n", id,
                       id == 0x68 ? "matches ADV7604 reset default" : "UNEXPECTED, expected 0x68");
            else { printf("ADV7604 id read failed: %s\n", rs_status_name(r)); rc = 1; }
        }
    }
    if (is_release) {
        int r = rs_release_receiver_reset(t);
        printf("release ADV7604 reset (PCA9539A port 0 := 0x33, 0x32): %s\n", rs_status_name(r));
        if (r == RS_OK) {
            uint8_t id = 0;
            r = rs_adv7604_read_id(t, &id);
            if (r == RS_OK)
                printf("ADV7604 IO reg 0xFB: 0x%02X (%s)\n", id,
                       id == 0x68 ? "matches ADV7604 reset default" : "UNEXPECTED, expected 0x68");
            else printf("ADV7604 id read: %s\n", rs_status_name(r));
        }
        if (r != RS_OK) rc = 1;
    }
    if (is_rxreset) {
        int r = rs_pulse_receiver_reset(t);
        printf("ADV7604 reset pulse (PCA9539A port 0 := 0x72, 0x32, 0x72): %s\n", rs_status_name(r));
        if (r == RS_OK) {
            struct timespec ts = {0, 50 * 1000000L};
            nanosleep(&ts, NULL);
            uint8_t id = 0;
            r = rs_adv7604_read_id(t, &id);
            if (r == RS_OK)
                printf("ADV7604 IO reg 0xFB: 0x%02X (%s)\n", id,
                       id == 0x68 ? "matches ADV7604 reset default" : "UNEXPECTED, expected 0x68");
            else printf("ADV7604 id read: %s\n", rs_status_name(r));
        }
        if (r != RS_OK) rc = 1;
    }
    if (is_rxstatus) {
        rs_rx_status rx;
        int r = rs_rx_read_status(t, &rx);
        if (r != RS_OK) { printf("rxstatus: %s\n", rs_status_name(r)); rc = 1; }
        else {
            printf("IO 0x0C = 0x%02X  power: %s\n", rx.io_0c, (rx.io_0c & 0x24) ? "chip or CP powered down" : "on");
            printf("IO 0x6A = 0x%02X  TMDS clock port A: %s, TMDS lock: %s, bit0: %s\n", rx.io_6a,
                   (rx.io_6a & 0x10) ? "detected" : "none", (rx.io_6a & 0xE0) == 0xE0 ? "locked" : "not locked",
                   (rx.io_6a & 0x01) ? "HDMI" : "DVI");
            printf("IO 0x6F = 0x%02X  cable/5V detect port A: %s\n", rx.io_6f, (rx.io_6f & 0x10) ? "yes" : "no");
            printf("IO 0x60 = 0x%02X\n", rx.io_60);
            printf("HDMI 0x05 = 0x%02X  HDMI mode: %s\n", rx.hdmi_05, (rx.hdmi_05 & 0x80) ? "HDMI" : "DVI/none");
            unsigned w = ((unsigned)rx.hdmi_07 << 8 | rx.hdmi_08) & 0xFFFu;
            unsigned h = ((unsigned)rx.hdmi_09 << 8 | rx.hdmi_0a) & 0xFFFu;
            printf("HDMI 0x07..0x0A = %02X %02X %02X %02X  active %u x %u (field 0)\n", rx.hdmi_07, rx.hdmi_08,
                   rx.hdmi_09, rx.hdmi_0a, w, h);
            printf("IO 0xF3..0xFE (sub-map addresses) =");
            for (int k = 0; k < 12; k++) printf(" %02X", rx.io_map_addr[k]);
            printf("\n");
        }
    }
    if (is_get) {
        uint8_t v = 0;
        int r = rs_i2c_read8(t, (uint8_t)gaddr, (uint8_t)greg, &v);
        if (r == RS_OK) printf("i2c 0x%02lx reg 0x%02lx = 0x%02X\n", gaddr, greg, v);
        else { printf("i2c 0x%02lx reg 0x%02lx: %s\n", gaddr, greg, rs_status_name(r)); rc = 1; }
    }
    t->close(t);
    fclose(log);
    printf("transcript: %s\n", tpath);
    return rc;
}
