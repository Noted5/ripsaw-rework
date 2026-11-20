/* HDCP detection and protected-content frame (see protect.h). */
#include "protect.h"

#include "ripsaw.h"
#include "screens.h"

int rs_rx_read_hdcp(rs_transport *t, int *encrypted)
{
    if (!t || !encrypted) return RS_ERR_ARG;
    uint8_t io6f = 0, h05 = 0;
    int r = rs_i2c_read8(t, 0x40, 0x6F, &io6f);
    if (r == RS_OK) r = rs_i2c_read8(t, 0x68, 0x05, &h05);
    if (r != RS_OK) return r;
    *encrypted = (io6f & 0x01) || (h05 & 0x40);
    return RS_OK;
}

void rs_make_protected_frame(uint8_t *uyvy, unsigned width, unsigned height)
{
    rs_make_screen(uyvy, width, height, RS_SCREEN_PROTECTED, NULL);
}
