/* Input video mode detection and FPGA format codes (see mode.h). */
#include "mode.h"

#include "ripsaw.h"

unsigned rs_mode_fps(unsigned tmds_mhz, unsigned htotal, unsigned vtotal)
{
    if (tmds_mhz == 0 || htotal == 0 || vtotal == 0) return 0;
    double f = (double)tmds_mhz * 1e6 / ((double)htotal * (double)vtotal);
    static const unsigned std[] = {24, 25, 30, 50, 60};
    for (unsigned i = 0; i < sizeof std / sizeof std[0]; i++) {
        double d = f / (double)std[i];
        if (d > 0.97 && d < 1.03) return std[i];
    }
    return 0;
}

int rs_mode_fpga_codes(const rs_mode *m, uint8_t *res, uint8_t *fr)
{
    if (!m || !res || !fr || m->interlaced) return -1;
    int rc;
    if (m->width == 1920 && m->height == 1080) rc = 12;
    else if (m->width == 1280 && m->height == 720) rc = 5;
    else if (m->width == 720 && m->height == 480) rc = 1;
    else if (m->width == 720 && m->height == 576) rc = 2;
    else if (m->width == 640 && m->height == 480) rc = 0;
    else return -1;
    int fc;
    switch (m->fps) {
    case 60: fc = 0; break;
    case 30: fc = 2; break;
    case 50: fc = 3; break;
    case 25: fc = 5; break;
    case 24: fc = 6; break;
    default: return -1;
    }
    *res = (uint8_t)rc;
    *fr = (uint8_t)fc;
    return 0;
}

#define HDMI 0x68

int rs_rx_read_mode(rs_transport *t, rs_mode *m)
{
    if (!t || !m) return RS_ERR_ARG;
    uint8_t r[16];
    static const uint8_t regs[] = {0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x1E, 0x1F, 0x26, 0x27, 0x06};
    for (unsigned i = 0; i < sizeof regs; i++) {
        int s = rs_i2c_read8(t, HDMI, regs[i], &r[i]);
        if (s != RS_OK) return s;
    }
    m->width = ((unsigned)(r[1] & 0x0F) << 8) | r[2];  /* 12-bit; 0x07[7:4] are status flags (live 0x57 0x80 = 1920) */
    m->height = ((unsigned)(r[3] & 0x0F) << 8) | r[4];
    m->interlaced = (r[5] & 0x20) != 0;
    m->htotal = ((unsigned)(r[6] & 0x1F) << 8) | r[7];
    m->vtotal = (((unsigned)(r[8] & 0x3F) << 8) | r[9]) / 2; /* half-lines */
    unsigned a = r[0], b = r[10];
    m->tmds_mhz = (a + b) / 2;
    if ((a > b ? a - b : b - a) > 1) m->tmds_mhz = 0; /* clock moving: not stable yet */
    m->fps = rs_mode_fps(m->tmds_mhz, m->htotal, m->vtotal);
    return RS_OK;
}
