/* Byte-exact allowlist. Keep in sync with docs/write-allowlist.md. */
#include "allowlist.h"

#include <string.h>

#include "batch_g.h"
#include "batch_t.h"
#include "batch_p.h"
#include "led.h"

typedef struct {
    const char *id;
    uint8_t ep;
    uint8_t len;
    uint8_t bytes[16];
} rs_allow_entry;

static const rs_allow_entry ALLOW[] = {
    /* P1: FPGA (I2C 0x20) register 0x00 version read, opcode 0x02. */
    {"P1", 0x01, 5, {0x02, 0x10, 0x01, 0x01, 0x00}},
    /* P2: ADV7604 IO map (I2C 0x40) register 0xFB read (reset default 0x68). */
    {"P2", 0x01, 5, {0x02, 0x20, 0x01, 0x01, 0xFB}},
    /* P4, P5: FPGA reg 0x05 (SYS_CTL) and 0x06 (VI_CLR_FMT) reads; the driver
     * reads both before modifying them (SetWorkMode 0x3cf04, SetVideoInputFormat 0x3c9dc). */
    {"P4", 0x01, 5, {0x02, 0x10, 0x01, 0x01, 0x05}},
    {"P5", 0x01, 5, {0x02, 0x10, 0x01, 0x01, 0x06}},
    /* P6, P7: VX8897 (I2C 0x30, wire 0x18) reg 0x8A and 0x0D reads; the driver
     * reads both before modifying them (CVX8897::SetAllOutputMode 0x2ff98).
     * Approved by the user 2026-11-19. */
    {"P6", 0x01, 5, {0x02, 0x18, 0x01, 0x01, 0x8A}},
    {"P7", 0x01, 5, {0x02, 0x18, 0x01, 0x01, 0x0D}},
    /* P8: FPGA reg 0x08 read (power-on value of the test-stream switch).
     * Approved by the user 2026-11-20. */
    {"P8", 0x01, 5, {0x02, 0x10, 0x01, 0x01, 0x08}},
    /* P9: FPGA reg 0x07 read (audio input format). Approved by the user 2026-11-20. */
    {"P9", 0x01, 5, {0x02, 0x10, 0x01, 0x01, 0x07}},
    /* P3a-f: PCA9539A (I2C 0xE8) register reads: input 0/1, output 2/3, config 6/7. */
    {"P3a", 0x01, 5, {0x02, 0x74, 0x01, 0x01, 0x00}},
    {"P3b", 0x01, 5, {0x02, 0x74, 0x01, 0x01, 0x01}},
    {"P3c", 0x01, 5, {0x02, 0x74, 0x01, 0x01, 0x02}},
    {"P3d", 0x01, 5, {0x02, 0x74, 0x01, 0x01, 0x03}},
    {"P3e", 0x01, 5, {0x02, 0x74, 0x01, 0x01, 0x06}},
    {"P3f", 0x01, 5, {0x02, 0x74, 0x01, 0x01, 0x07}},
    /* W1, W2: PCA9539A output port 0 := 0x33, then 0x32 (ADV7604 reset release,
     * as in the driver's constructor). Approved by the user 2026-11-19. */
    {"W1", 0x01, 5, {0x01, 0x74, 0x01, 0x02, 0x33}},
    {"W2", 0x01, 5, {0x01, 0x74, 0x01, 0x02, 0x32}}, /* also W4 (pin 6 := 0) */
    /* W3, W5: PCA9539A output port 0 := 0x72 (pin 6 := 1), ADV7604 reset pulse
     * as in TVAPP_MainReset. Approved by the user 2026-11-19. */
    {"W3/W5", 0x01, 5, {0x01, 0x74, 0x01, 0x02, 0x72}},
    /* Batch V (docs/batches/V-board-config.md), approved by the user 2026-11-19. */
    {"V1-a", 0x01, 5, {0x01, 0x74, 0x01, 0x03, 0x4F}}, /* PCA output P1 := 0x4F (pin 1.7 low) */
    {"V1-b", 0x01, 5, {0x01, 0x74, 0x01, 0x07, 0x09}}, /* PCA config P1 := 0x09 (pin 1.7 output) */
    {"V2-a", 0x01, 5, {0x01, 0x74, 0x01, 0x02, 0x62}}, /* VX8897 reset: pin 4 := 0 (V2-b = W3/W5 bytes) */
    {"V2-c", 0x01, 5, {0x01, 0x18, 0x01, 0x8A, 0x02}}, /* VX8897 0x8A := 0x02 */
    {"V2-d", 0x01, 5, {0x01, 0x18, 0x01, 0x0D, 0x80}}, /* VX8897 0x0D := 0x80 */
    /* Batch G1 (docs/batches/G-gl730-audio-mixer.md), approved by the user 2026-11-20:
     * GL730 reset pulse on PCA9539A pin 1.7 (CF, 4F = V1-a, CF). */
    {"G1", 0x01, 5, {0x01, 0x74, 0x01, 0x03, 0xCF}},
    /* Batch T2 (docs/batches/T-hdmi-transmitter.md), approved by the user 2026-11-20:
     * ADV7511 0xD5 := 0x00 (clear black image, the driver's unmute). */
    {"T2", 0x01, 5, {0x01, 0x3D, 0x01, 0xD5, 0x00}},
    /* Batch T3, approved by the user 2026-11-20: ADV7511 video input = YCbCr 4:2:2 16-bit,
     * 8-bit, style 1, RGB out, normal bit order (driver TXAPI_SendAVInfoFrame path). */
    {"T3-a", 0x01, 5, {0x01, 0x3D, 0x01, 0x15, 0x21}},
    {"T3-b", 0x01, 5, {0x01, 0x3D, 0x01, 0x16, 0x30}},
    {"T3-c", 0x01, 5, {0x01, 0x3D, 0x01, 0x48, 0x00}},
    /* Batch T5, approved by the user 2026-11-20: HDMI mode + pass-through audio (driver 0x54a04, 0x53e14). */
    /* Batch G4 (docs/batches/G-gl730-audio-mixer.md), diagnostic approved by the user 2026-11-20:
     * GL730 gain-matrix probes; restores use existing G2/G3 pairs. */
    {"G4-1", 0x01, 5, {0x01, 0x4A, 0x01, 0x45, 0x3F}},
    {"G4-2", 0x01, 5, {0x01, 0x4A, 0x01, 0x46, 0x3F}},
    {"G4-3", 0x01, 5, {0x01, 0x4A, 0x01, 0x49, 0x00}},
    {"G4-4", 0x01, 5, {0x01, 0x4A, 0x01, 0x4A, 0x00}},
    {"G4-5", 0x01, 5, {0x01, 0x4A, 0x01, 0x4B, 0x00}},
    {"G4-6", 0x01, 5, {0x01, 0x4A, 0x01, 0x4C, 0x00}},
    /* Batch C1 (docs/batches/G-gl730-audio-mixer.md), approved by the user 2026-11-20: TI TLV320AIC3101
     * (0x30 -> wire 0x18, bus 0) start-up exactly as the driver's TI3101Init for USB PID 0x0D00.
     * Pin 5 high again is the existing W3/W5 packet (0x72). */
    {"C1-RST", 0x01, 5, {0x01, 0x74, 0x01, 0x02, 0x52}}, /* PCA9539A P0 pin 5 := 0 (codec reset) */
    /* Batch P2 (docs/batches/P2-tmds-pll-gear.md), approved by the user 2026-11-20: HDMI 0x9D := 0x00 after lock. */
    {"P2", 0x01, 5, {0x01, 0x34, 0x01, 0x9D, 0x00}},
    /* Batch M1, approved by the user 2026-11-20: PCA9539A P0 pins 0/1 = (1, 0): HDMI audio source
     * (driver constructor 0x40390 with audio pin 3). Pins 4, 5, 6 unchanged. */
    {"M1", 0x01, 5, {0x01, 0x74, 0x01, 0x02, 0x71}},
    {"C1-03", 0x01, 5, {0x01, 0x18, 0x01, 0x03, 0x91}},
    {"C1-04", 0x01, 5, {0x01, 0x18, 0x01, 0x04, 0x10}},
    {"C1-05", 0x01, 5, {0x01, 0x18, 0x01, 0x05, 0x00}},
    {"C1-06", 0x01, 5, {0x01, 0x18, 0x01, 0x06, 0x00}},
    {"C1-0B", 0x01, 5, {0x01, 0x18, 0x01, 0x0B, 0x01}},
    {"C1-08", 0x01, 5, {0x01, 0x18, 0x01, 0x08, 0xC0}},
    {"C1-09", 0x01, 5, {0x01, 0x18, 0x01, 0x09, 0x30}},
    {"C1-0C", 0x01, 5, {0x01, 0x18, 0x01, 0x0C, 0x00}},
    {"C1-15", 0x01, 5, {0x01, 0x18, 0x01, 0x15, 0x78}},
    {"C1-18", 0x01, 5, {0x01, 0x18, 0x01, 0x18, 0x78}},
    {"C1-0F", 0x01, 5, {0x01, 0x18, 0x01, 0x0F, 0x0D}},
    {"C1-16", 0x01, 5, {0x01, 0x18, 0x01, 0x16, 0x1C}},
    {"C1-10", 0x01, 5, {0x01, 0x18, 0x01, 0x10, 0x0D}},
    {"C1-13", 0x01, 5, {0x01, 0x18, 0x01, 0x13, 0x1C}},
    {"T5-a", 0x01, 5, {0x01, 0x3D, 0x01, 0xAF, 0x06}},
    {"T5-b", 0x01, 5, {0x01, 0x3D, 0x01, 0x0B, 0x8E}},
    {"T5-c", 0x01, 5, {0x01, 0x3D, 0x01, 0x0C, 0xC4}},
    {"T5-d", 0x01, 5, {0x01, 0x3D, 0x01, 0x44, 0x09}},
    {"T5-e", 0x01, 5, {0x01, 0x3D, 0x01, 0x44, 0x49}},
    {"T5-f", 0x01, 5, {0x01, 0x3D, 0x01, 0x44, 0x69}},
    /* Batch A (docs/batches/A-audio.md), approved by the user 2026-11-20. */
    {"A-FMT", 0x01, 5, {0x01, 0x10, 0x01, 0x07, 0x0F}}, /* FPGA 0x07 := 0x0F (audio input, INF AUDIO_ENDIAN 0) */
    /* Batch R (docs/batches/R-restart.md), approved by the user 2026-11-20. */
    {"R-FLUSH", 0x01, 1, {0x14}}, /* FX3 stream flush/reset (opcode 0x14, no reply) */
    /* Batch L (docs/batches/L-live-capture.md), approved by the user 2026-11-20. */
    {"L-IDLE", 0x01, 5, {0x01, 0x10, 0x01, 0x05, 0x00}}, /* FPGA 0x05 := 0x00 (SetIdleMode) */
    /* Batch F (docs/batches/F-fpga-stream.md), approved by the user 2026-11-19. */
    {"F-FMT", 0x01, 5, {0x01, 0x10, 0x01, 0x06, 0x00}},   /* FPGA 0x06 := UYVY */
    {"F-RES", 0x01, 5, {0x01, 0x10, 0x01, 0x01, 0x0C}},   /* FPGA 0x01 := 1920x1080 */
    {"F-FR", 0x01, 5, {0x01, 0x10, 0x01, 0x02, 0x00}},    /* FPGA 0x02 := 60p */
    /* Batch F2 (docs/batches/F2-video-modes.md), approved by the user 2026-11-20: other EDID modes. */
    {"F2-RES-640x480", 0x01, 5, {0x01, 0x10, 0x01, 0x01, 0x00}},
    {"F2-RES-720x480", 0x01, 5, {0x01, 0x10, 0x01, 0x01, 0x01}},
    {"F2-RES-720x576", 0x01, 5, {0x01, 0x10, 0x01, 0x01, 0x02}},
    {"F2-RES-1280x720", 0x01, 5, {0x01, 0x10, 0x01, 0x01, 0x05}},
    {"F2-FR-30p", 0x01, 5, {0x01, 0x10, 0x01, 0x02, 0x02}},
    {"F2-FR-50p", 0x01, 5, {0x01, 0x10, 0x01, 0x02, 0x03}},
    {"F2-FR-25p", 0x01, 5, {0x01, 0x10, 0x01, 0x02, 0x05}},
    {"F2-FR-24p", 0x01, 5, {0x01, 0x10, 0x01, 0x02, 0x06}},
    {"F-WORK", 0x01, 5, {0x01, 0x10, 0x01, 0x05, 0x02}},  /* FPGA 0x05 := 0x02 (from 0x00) */
    {"F-START", 0x01, 5, {0x01, 0x10, 0x01, 0x08, 0x03}}, /* FPGA 0x08 := 3 */
    {"F-STOP", 0x01, 5, {0x01, 0x10, 0x01, 0x08, 0x01}},  /* FPGA 0x08 := 1 */
    /* Batch E (docs/batches/E-edid.md), approved by the user 2026-11-19. */
    {"E-SPA", 0x01, 5, {0x01, 0x32, 0x01, 0x76, 0x9F}}, /* repeater 0x76: SPA location */
    {"E-EN", 0x01, 5, {0x01, 0x32, 0x01, 0x77, 0x01}},  /* repeater 0x77: EDID on port A */
    {"E-HPD", 0x01, 5, {0x01, 0x74, 0x01, 0x02, 0x76}}, /* PCA9539A pin 2 := 1 (hot-plug pulse) */
    /* Batch C2 (docs/batches/C-cec-listen.md), approved by the user 2026-11-25, corrected after C1
     * (approved again the same day): ADV7604 CEC map (0x80 -> wire 0x40), listen only. Power bit
     * only (power-on value 0x3E), no logical address, no transmit registers. */
    {"C-PWR", 0x01, 5, {0x01, 0x40, 0x01, 0x2A, 0x3F}},   /* CEC power up: 0x3E | bit 0 */
    {"C-RX", 0x01, 5, {0x01, 0x40, 0x01, 0x26, 0x01}},    /* receive enable / re-arm */
    {"C-RXOFF", 0x01, 5, {0x01, 0x40, 0x01, 0x26, 0x00}}, /* receive off */
    {"C-OFF", 0x01, 5, {0x01, 0x40, 0x01, 0x2A, 0x3E}},   /* CEC power down: back to 0x3E */
    /* Batch C3 (docs/batches/C-cec-listen.md), approved by the user 2026-11-25: one header-only CEC
     * poll from 15 (unregistered) to 4, then to 8. Nothing else is ever transmitted. */
    {"C-TXB4", 0x01, 5, {0x01, 0x40, 0x01, 0x00, 0xF4}},  /* TX header: 15 -> 4 */
    {"C-TXB8", 0x01, 5, {0x01, 0x40, 0x01, 0x00, 0xF8}},  /* TX header: 15 -> 8 */
    {"C-TXL", 0x01, 5, {0x01, 0x40, 0x01, 0x10, 0x01}},   /* TX length 1 (poll) */
    {"C-TXGO", 0x01, 5, {0x01, 0x40, 0x01, 0x11, 0x01}},  /* TX enable: send */
    {"C-TXOFF", 0x01, 5, {0x01, 0x40, 0x01, 0x11, 0x00}}, /* TX off (power-on value) */
    /* Batch C4 (docs/batches/C-cec-listen.md), approved by the user 2026-11-25: ADV7604 IO-map CEC
     * interrupt block only (status 0x4D, clear 0x4E, mask 0x50), so the poll/receive result latches. */
    {"I-MASK", 0x01, 5, {0x01, 0x20, 0x01, 0x50, 0x0F}},  /* CEC interrupt mask: 4 CEC events */
    {"I-CLR", 0x01, 5, {0x01, 0x20, 0x01, 0x4E, 0x0F}},   /* clear latched CEC status */
    {"I-MASK0", 0x01, 5, {0x01, 0x20, 0x01, 0x50, 0x00}}, /* mask off (power-on and driver value) */
};

static uint8_t edid_image[256];
static bool edid_set = false;

void rs_allowlist_set_edid(const uint8_t *image256)
{
    if (image256 == NULL) {
        memset(edid_image, 0, sizeof edid_image);
        edid_set = false;
        return;
    }
    memcpy(edid_image, image256, sizeof edid_image);
    edid_set = true;
}

bool rs_allowlist_check(uint8_t ep, const uint8_t *pkt, size_t len, const char **id)
{
    if (pkt == NULL) {
        if (id) *id = "null packet";
        return false;
    }
    for (size_t i = 0; i < sizeof ALLOW / sizeof ALLOW[0]; i++) {
        const rs_allow_entry *a = &ALLOW[i];
        if (a->ep == ep && a->len == len && memcmp(a->bytes, pkt, len) == 0) {
            if (id) *id = a->id;
            return true;
        }
    }
    /* Batch P (docs/batches/P-power-up.md), approved by the user 2026-11-19:
     * exactly the 36 packets of the approved dry run. */
    if (ep == 0x01 && len == 5) {
        for (size_t i = 0; i < RS_BATCH_P_APPROVED_COUNT; i++) {
            if (memcmp(RS_BATCH_P_APPROVED[i], pkt, 5) == 0) {
                if (id) *id = "P-BATCH";
                return true;
            }
        }
    }
    /* Batch G2 (docs/batches/G-gl730-audio-mixer.md), approved by the user 2026-11-20:
     * GL730 (0x94 -> wire 0x4A) writes whose (register, value) is in the reviewed table. */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x01 && pkt[1] == 0x4A && pkt[2] == 0x01) {
        for (size_t i = 0; i < RS_BATCH_G2_COUNT; i++) {
            if (RS_BATCH_G2[i][0] == pkt[3] && RS_BATCH_G2[i][1] == pkt[4]) {
                if (id) *id = "G2";
                return true;
            }
        }
        /* Batch G3, approved by the user 2026-11-20: volume pairs := 0x00. */
        for (size_t i = 0; i < RS_BATCH_G3_COUNT; i++) {
            if (RS_BATCH_G3[i][0] == pkt[3] && RS_BATCH_G3[i][1] == pkt[4]) {
                if (id) *id = "G3";
                return true;
            }
        }
    }
    /* Batch T1 (docs/batches/T-hdmi-transmitter.md), approved by the user 2026-11-20:
     * ADV7511 (0x7A -> wire 0x3D) writes whose (register, value) is in the reviewed table. */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x01 && pkt[1] == 0x3D && pkt[2] == 0x01) {
        for (size_t i = 0; i < RS_BATCH_T1_COUNT; i++) {
            if (RS_BATCH_T1[i][0] == pkt[3] && RS_BATCH_T1[i][1] == pkt[4]) {
                if (id) *id = "T1";
                return true;
            }
        }
    }
    /* Batch E: EDID RAM writes (map 0x6C -> wire 0x36) must equal the
     * registered, hash-verified image byte at that offset. */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x01 && pkt[1] == 0x36 && pkt[2] == 0x01) {
        if (edid_set && pkt[4] == edid_image[pkt[3]]) {
            if (id) *id = "E-EDID";
            return true;
        }
        if (id) *id = edid_set ? "EDID byte differs from verified image" : "no verified EDID image";
        return false;
    }
    /* Read patterns (decision 004): single-byte register reads, opcode 0x02,
     * of the ADV7604 IO (0x40), HDMI (0x68), repeater (0x64) and EDID (0x6C) maps. */
    static const struct { const char *id; uint8_t addr7; } READ_PATTERN[] = {
        {"R1", 0x20},
        {"R2", 0x34},
        {"R3", 0x32}, /* repeater/KSV map 0x64 (IO 0xF9 = 0x64 on the card) */
        {"R4", 0x36}, /* EDID map 0x6C (IO 0xFA = 0x6C on the card) */
        {"R5", 0x22}, /* CP map 0x44 (IO 0xFD = 0x44 on the card) */
        {"R6", 0x26}, /* AFE map 0x4C (IO 0xF8 = 0x4C on the card) */
    };
    if (ep == 0x01 && len == 5 && pkt[0] == 0x02 && pkt[2] == 0x01 && pkt[3] == 0x01) {
        for (size_t i = 0; i < sizeof READ_PATTERN / sizeof READ_PATTERN[0]; i++) {
            if (pkt[1] == READ_PATTERN[i].addr7) {
                if (id) *id = READ_PATTERN[i].id;
                return true;
            }
        }
    }
    /* R7: GL730 (0x94 -> wire 0x4A) one-byte reads of exactly the registers the
     * driver reads back: 0x00-0x7F except 0x04 and 0x62-0x7D. Approved 2026-11-20. */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x02 && pkt[1] == 0x4A && pkt[2] == 0x01 && pkt[3] == 0x01 &&
        pkt[4] <= 0x7F && pkt[4] != 0x04 && !(pkt[4] >= 0x62 && pkt[4] <= 0x7D)) {
        if (id) *id = "R7";
        return true;
    }
    /* R8: suspected TI TLV320AIC3101 codec (0x30 -> wire 0x18) on I2C bus 1 (opcode 0x04),
     * one-byte reads of page-0 registers 0x00-0x6D. Approved by the user 2026-11-20. */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x04 && pkt[1] == 0x18 && pkt[2] == 0x01 && pkt[3] == 0x01 &&
        pkt[4] <= 0x6D) {
        if (id) *id = "R8";
        return true;
    }
    /* R9: suspected ADV7511-family HDMI transmitter main map (0x7A -> wire 0x3D), bus 0,
     * one-byte reads of 0x00-0xFF. Approved by the user 2026-11-20. */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x02 && pkt[1] == 0x3D && pkt[2] == 0x01 && pkt[3] == 0x01) {
        if (id) *id = "R9";
        return true;
    }
    /* R10: ADV7511 EDID memory (0x7E -> wire 0x3F), the monitor's EDID as read by the TX,
     * one-byte reads of 0x00-0xFF. Approved by the user 2026-11-20. */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x02 && pkt[1] == 0x3F && pkt[2] == 0x01 && pkt[3] == 0x01) {
        if (id) *id = "R10";
        return true;
    }
    /* R11: chip at 0x30 (wire 0x18) on bus 0, page-0 reads 0x00-0x6D (identity check: VX8897 or
     * TI AIC3101). Approved by the user 2026-11-20. */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x02 && pkt[1] == 0x18 && pkt[2] == 0x01 && pkt[3] == 0x01 &&
        pkt[4] <= 0x6D) {
        if (id) *id = "R11";
        return true;
    }
    /* R13: ADV7604 CEC map (0x80 -> wire 0x40) one-byte reads of 0x00-0x2F. Approved by the user
     * 2026-11-25 (docs/batches/C-cec-listen.md). */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x02 && pkt[1] == 0x40 && pkt[2] == 0x01 && pkt[3] == 0x01 &&
        pkt[4] <= 0x2F) {
        if (id) *id = "R13";
        return true;
    }
    /* R12: FPGA (0x20 -> wire 0x10) LED/PWM register reads 0x80-0x89. Approved by the user 2026-11-20. */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x02 && pkt[1] == 0x10 && pkt[2] == 0x01 && pkt[3] == 0x01 &&
        pkt[4] >= 0x80 && pkt[4] <= 0x89) {
        if (id) *id = "R12";
        return true;
    }
    /* Batch L2 (docs/batches/L2-led.md), approved by the user 2026-11-20: FPGA LED/PWM writes whose
     * (register, value) occurs in the driver's PWM init or one of its LED presets (src/core/led.c). */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x01 && pkt[1] == 0x10 && pkt[2] == 0x01 && pkt[3] >= 0x80 &&
        pkt[3] <= 0x89 && rs_led_pair_allowed(pkt[3], pkt[4])) {
        if (id) *id = "L2";
        return true;
    }
    /* Batch L3 (docs/batches/L3-led-brightness.md), approved by the user 2026-11-22: FPGA LED level 0x81 and
     * ramp target 0x82, any value 0x00..0x64 (0..100 %), for the brightness slider. Driver values match L2 first. */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x01 && pkt[1] == 0x10 && pkt[2] == 0x01 && (pkt[3] == 0x81 || pkt[3] == 0x82) &&
        pkt[4] <= 0x64) {
        if (id) *id = "L3";
        return true;
    }
    /* Batch S1 (docs/batches/S1-picture-adjust.md), approved by the user 2026-11-20: ADV7604 CP map
     * (0x44 -> wire 0x22) contrast 0x3A, saturation 0x3B, brightness 0x3C (any value); video-adjust
     * enable 0x3E only 0x80 (on) or 0x00 (off, the power-on value read). */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x01 && pkt[1] == 0x22 && pkt[2] == 0x01 &&
        ((pkt[3] >= 0x3A && pkt[3] <= 0x3C) || (pkt[3] == 0x3E && (pkt[4] == 0x80 || pkt[4] == 0x00)))) {
        if (id) *id = "S1";
        return true;
    }
    /* Batch V1 (docs/batches/V1-volume.md), approved by the user 2026-11-21: CS42L73 mixer (0x94 -> wire 0x4A)
     * capture volume 0x45/0x46 (ASP <- input path) and pass-through volume 0x4D/0x4E (VSP <- input path),
     * attenuation 0x00 (0 dB) .. 0x3E (-62 dB), 0x3F mute. */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x01 && pkt[1] == 0x4A && pkt[2] == 0x01 &&
        (pkt[3] == 0x45 || pkt[3] == 0x46 || pkt[3] == 0x4D || pkt[3] == 0x4E) && pkt[4] <= 0x3F) {
        if (id) *id = "V1";
        return true;
    }
    /* Batch V2 (docs/batches/V2-hdmi-volume.md), approved by the user 2026-11-22: CS42L73 mixer (wire 0x4A)
     * HDMI ("game") input: to USB capture 0x47/0x48, to HDMI OUT 0x4F/0x50, attenuation 0x00..0x3F. */
    if (ep == 0x01 && len == 5 && pkt[0] == 0x01 && pkt[1] == 0x4A && pkt[2] == 0x01 &&
        (pkt[3] == 0x47 || pkt[3] == 0x48 || pkt[3] == 0x4F || pkt[3] == 0x50) && pkt[4] <= 0x3F) {
        if (id) *id = "V2";
        return true;
    }
    /* Batch X1 (aux mix test) was withdrawn 2026-11-22: its four packets are no longer allowed. */
    if (id) *id = "not on allowlist";
    return false;
}
