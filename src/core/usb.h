/* Real USB transport for the Ripsaw (libusb 1.0). */
#ifndef RS_USB_H
#define RS_USB_H
#include <stdio.h>
#include "transport.h"

#define RS_VID 0x1532
#define RS_PID 0x0D00

typedef struct {
    int speed;              /* libusb_speed */
    unsigned bus, address;
    char serial[64];
    unsigned bcd_device;
} rs_usb_info;

/* Finds the first 1532:0D00 device, opens it and claims interface 0.
 * Every transfer (and the open/claim/close steps) is written to transcript,
 * which must be non-NULL. OUT packets are checked against the allowlist and
 * refused before reaching libusb if they are not listed.
 * On failure returns NULL and sets *status and *detail (libusb error name). */
rs_transport *rs_usb_open(FILE *transcript, rs_usb_info *info, int *status, const char **detail);

#endif
