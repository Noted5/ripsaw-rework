/*
 * descdump: read-only USB descriptor dump for the Razer Ripsaw (1532:0D00).
 *
 * Safety: this program sends no vendor or class requests. It reads the
 * descriptors the OS has cached (device + configuration), and only if
 * --bos is given it opens the device and sends one standard
 * GET_DESCRIPTOR(BOS) request. It never claims an interface, never
 * resets the device and never sets a configuration.
 * Every control transfer it sends is appended to the transcript file.
 */
#include <libusb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define RIPSAW_VID 0x1532
#define RIPSAW_PID 0x0D00

static const char *xfer_type(uint8_t attr)
{
    switch (attr & 0x3) {
    case LIBUSB_ENDPOINT_TRANSFER_TYPE_CONTROL: return "control";
    case LIBUSB_ENDPOINT_TRANSFER_TYPE_ISOCHRONOUS: return "isochronous";
    case LIBUSB_ENDPOINT_TRANSFER_TYPE_BULK: return "bulk";
    default: return "interrupt";
    }
}

static const char *speed_name(int s)
{
    switch (s) {
    case LIBUSB_SPEED_LOW: return "low (1.5 Mb/s)";
    case LIBUSB_SPEED_FULL: return "full (12 Mb/s)";
    case LIBUSB_SPEED_HIGH: return "high (480 Mb/s)";
    case LIBUSB_SPEED_SUPER: return "super (5 Gb/s)";
    case LIBUSB_SPEED_SUPER_PLUS: return "super+ (10 Gb/s)";
    default: return "unknown";
    }
}

static void hexdump(const unsigned char *p, int n)
{
    for (int i = 0; i < n; i++)
        printf("%02x%s", p[i], (i % 16 == 15 || i == n - 1) ? "\n" : " ");
}

static void dump_endpoint(libusb_context *ctx, const struct libusb_endpoint_descriptor *ep)
{
    printf("      Endpoint 0x%02x (%s %s)\n", ep->bEndpointAddress,
           (ep->bEndpointAddress & 0x80) ? "IN" : "OUT", xfer_type(ep->bmAttributes));
    printf("        bmAttributes   0x%02x\n", ep->bmAttributes);
    printf("        wMaxPacketSize %u\n", ep->wMaxPacketSize);
    printf("        bInterval      %u\n", ep->bInterval);
    struct libusb_ss_endpoint_companion_descriptor *comp = NULL;
    if (libusb_get_ss_endpoint_companion_descriptor(ctx, ep, &comp) == LIBUSB_SUCCESS) {
        printf("        SS companion: bMaxBurst %u (=%u packets/burst), bmAttributes 0x%02x, wBytesPerInterval %u\n",
               comp->bMaxBurst, comp->bMaxBurst + 1u, comp->bmAttributes, comp->wBytesPerInterval);
        if ((ep->bmAttributes & 3) == LIBUSB_ENDPOINT_TRANSFER_TYPE_BULK)
            printf("          bulk MaxStreams exponent %u\n", comp->bmAttributes & 0x1f);
        else if ((ep->bmAttributes & 3) == LIBUSB_ENDPOINT_TRANSFER_TYPE_ISOCHRONOUS)
            printf("          isoch Mult %u\n", comp->bmAttributes & 0x3);
        libusb_free_ss_endpoint_companion_descriptor(comp);
    } else {
        printf("        SS companion: none\n");
    }
}

int main(int argc, char **argv)
{
    int want_bos = 0;
    const char *transcript_path = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--bos") == 0) want_bos = 1;
        else if (strcmp(argv[i], "--transcript") == 0 && i + 1 < argc) transcript_path = argv[++i];
        else { fprintf(stderr, "usage: %s [--bos --transcript FILE]\n", argv[0]); return 2; }
    }
    if (want_bos && !transcript_path) {
        fprintf(stderr, "--bos opens the device, so --transcript FILE is required\n");
        return 2;
    }

    libusb_context *ctx = NULL;
    int r = libusb_init_context(&ctx, NULL, 0);
    if (r) { fprintf(stderr, "libusb_init_context: %s\n", libusb_error_name(r)); return 1; }
    const struct libusb_version *v = libusb_get_version();
    printf("libusb %u.%u.%u.%u\n", v->major, v->minor, v->micro, v->nano);

    libusb_device **list = NULL;
    ssize_t n = libusb_get_device_list(ctx, &list);
    int found = 0, rc = 0;
    for (ssize_t i = 0; i < n; i++) {
        libusb_device *dev = list[i];
        struct libusb_device_descriptor dd;
        if (libusb_get_device_descriptor(dev, &dd) || dd.idVendor != RIPSAW_VID || dd.idProduct != RIPSAW_PID)
            continue;
        found++;
        uint8_t ports[8];
        int np = libusb_get_port_numbers(dev, ports, sizeof ports);
        printf("\nDevice %04x:%04x  bus %u  address %u  port path", dd.idVendor, dd.idProduct,
               libusb_get_bus_number(dev), libusb_get_device_address(dev));
        for (int p = 0; p < np; p++) printf("%s%u", p ? "." : " ", ports[p]);
        printf("\n  negotiated speed: %s\n", speed_name(libusb_get_device_speed(dev)));
        printf("  Device descriptor:\n");
        printf("    bcdUSB 0x%04x  class 0x%02x/0x%02x/0x%02x  bMaxPacketSize0 %u\n", dd.bcdUSB,
               dd.bDeviceClass, dd.bDeviceSubClass, dd.bDeviceProtocol, dd.bMaxPacketSize0);
        printf("    bcdDevice 0x%04x  iManufacturer %u  iProduct %u  iSerialNumber %u  bNumConfigurations %u\n",
               dd.bcdDevice, dd.iManufacturer, dd.iProduct, dd.iSerialNumber, dd.bNumConfigurations);

        for (uint8_t c = 0; c < dd.bNumConfigurations; c++) {
            struct libusb_config_descriptor *cfg = NULL;
            r = libusb_get_config_descriptor(dev, c, &cfg);
            if (r) { printf("  config %u: %s\n", c, libusb_error_name(r)); rc = 1; continue; }
            printf("  Configuration %u: bConfigurationValue %u  bNumInterfaces %u  bmAttributes 0x%02x  MaxPower %u (x8 mA at SS)  iConfiguration %u\n",
                   c, cfg->bConfigurationValue, cfg->bNumInterfaces, cfg->bmAttributes, cfg->MaxPower, cfg->iConfiguration);
            if (cfg->extra_length) { printf("    config extra (%d bytes):\n", cfg->extra_length); hexdump(cfg->extra, cfg->extra_length); }
            for (int ifn = 0; ifn < cfg->bNumInterfaces; ifn++) {
                const struct libusb_interface *itf = &cfg->interface[ifn];
                for (int a = 0; a < itf->num_altsetting; a++) {
                    const struct libusb_interface_descriptor *id = &itf->altsetting[a];
                    printf("    Interface %u alt %u: class 0x%02x/0x%02x/0x%02x  bNumEndpoints %u  iInterface %u\n",
                           id->bInterfaceNumber, id->bAlternateSetting, id->bInterfaceClass,
                           id->bInterfaceSubClass, id->bInterfaceProtocol, id->bNumEndpoints, id->iInterface);
                    if (id->extra_length) { printf("      interface extra (%d bytes):\n", id->extra_length); hexdump(id->extra, id->extra_length); }
                    for (int e = 0; e < id->bNumEndpoints; e++) dump_endpoint(ctx, &id->endpoint[e]);
                }
            }
            libusb_free_config_descriptor(cfg);
        }

        if (want_bos) {
            FILE *t = fopen(transcript_path, "a");
            if (!t) { perror("transcript"); rc = 1; continue; }
            libusb_device_handle *h = NULL;
            r = libusb_open(dev, &h);
            fprintf(t, "# %ld descdump open: %s\n", (long)time(NULL), libusb_error_name(r));
            if (r == 0) {
                struct libusb_bos_descriptor *bos = NULL;
                /* Standard GET_DESCRIPTOR(BOS): bmRequestType 0x80, bRequest 0x06, wValue 0x0F00, wIndex 0. */
                r = libusb_get_bos_descriptor(h, &bos);
                fprintf(t, "IN  bmRequestType=0x80 bRequest=0x06 wValue=0x0f00 wIndex=0x0000 (GET_DESCRIPTOR BOS, via libusb_get_bos_descriptor, 5 then wTotalLength) result=%s\n",
                        libusb_error_name(r));
                if (r == 0) {
                    printf("  BOS: %u capabilities\n", bos->bNumDeviceCaps);
                    for (int k = 0; k < bos->bNumDeviceCaps; k++) {
                        const struct libusb_bos_dev_capability_descriptor *cap = bos->dev_capability[k];
                        printf("    cap type 0x%02x, %u bytes: ", cap->bDevCapabilityType, cap->bLength);
                        hexdump(cap->dev_capability_data, cap->bLength - 3);
                    }
                    libusb_free_bos_descriptor(bos);
                } else {
                    printf("  BOS: %s\n", libusb_error_name(r));
                }
                libusb_close(h);
                fprintf(t, "# descdump close\n");
            } else {
                printf("  open: %s\n", libusb_error_name(r));
            }
            fclose(t);
        }
    }
    libusb_free_device_list(list, 1);
    libusb_exit(ctx);
    if (!found) { fprintf(stderr, "no %04x:%04x device found\n", RIPSAW_VID, RIPSAW_PID); return 1; }
    return rc;
}
