/* Hardware-free tests for the Ripsaw core: encoders, allowlist, transcript
 * format and replay-driven operations. */
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include "test_compat.h"
#include <stdlib.h>
#include <string.h>

#include "allowlist.h"
#include "batch.h"
#include "batch_p.h"
#include "batch_g.h"
#include "batch_t.h"
#include "tx.h"
#include "bringup.h"
#include "latency.h"
#include "mode.h"
#include "protect.h"
#include "cmd.h"
#include "led.h"
#include "screens.h"
#include "platform.h"
#include "ripsaw.h"
#include "transcript.h"
#include "transport.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        checks++;                                                                \
        if (!(cond)) {                                                           \
            failures++;                                                          \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                        \
    } while (0)

static void test_i2c_read_encodes_fpga_version_read(void)
{
    uint8_t reg = 0x00, out[16];
    int n = rs_encode_i2c_read(0x20, &reg, 1, 1, 0, out, sizeof out);
    const uint8_t expect[] = {0x02, 0x10, 0x01, 0x01, 0x00};
    CHECK(n == 5);
    CHECK(n == 5 && memcmp(out, expect, 5) == 0);
}

static void test_i2c_read_bus1_uses_opcode_04(void)
{
    uint8_t reg = 0x06, out[16];
    int n = rs_encode_i2c_read(0x20, &reg, 1, 1, 1, out, sizeof out);
    CHECK(n == 5 && out[0] == 0x04);
}

static void test_i2c_read_refuses_eeprom_address_a0(void)
{
    uint8_t reg[2] = {0, 0}, out[16];
    CHECK(rs_encode_i2c_read(0xA0, reg, 2, 1, 0, out, sizeof out) == -1);
}

static void test_i2c_read_refuses_odd_address_bad_bus_and_small_buffer(void)
{
    uint8_t reg = 0, out[4];
    CHECK(rs_encode_i2c_read(0x21, &reg, 1, 1, 0, out, 16 > sizeof out ? sizeof out : 16) == -1);
    CHECK(rs_encode_i2c_read(0x20, &reg, 1, 1, 2, out, sizeof out) == -1);
    CHECK(rs_encode_i2c_read(0x20, &reg, 1, 1, 0, out, 4) == -1); /* needs 5 */
    CHECK(rs_encode_i2c_read(0x20, &reg, 1, 0, 0, out, sizeof out) == -1); /* rlen 0 */
}

/* Review item 5: a reply that arrives after its read timed out must not be taken as the answer to the
 * next read. After a timeout the next read first empties the reply endpoint. */
static void test_late_reply_is_drained_before_the_next_read(void)
{
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0210010100 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=TIMEOUT transferred=0 data=\n"       /* read A: no answer in time */
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=64\n"          /* drain: A's late reply */
        "IN ep=0x81 cap=1024 status=TIMEOUT transferred=0 data=\n"       /* drain: endpoint empty */
        "OUT ep=0x01 len=5 data=0210010105 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=02\n"          /* read B: its own reply */
        "OUT ep=0x01 len=5 data=0210010106 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=00\n");        /* read C: no drain needed */
    CHECK(t != NULL);
    if (!t) return;
    uint8_t v = 0xEE;
    CHECK(rs_i2c_read8(t, 0x20, 0x00, &v) == RS_ERR_TIMEOUT);
    CHECK(rs_i2c_read8(t, 0x20, 0x05, &v) == RS_OK && v == 0x02); /* not the late 0x64 */
    CHECK(rs_i2c_read8(t, 0x20, 0x06, &v) == RS_OK && v == 0x00);
    t->close(t);
}

static void test_allowlist_accepts_p1_exactly(void)
{
    const uint8_t p1[] = {0x02, 0x10, 0x01, 0x01, 0x00};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, p1, sizeof p1, &id));
    CHECK(id && strcmp(id, "P1") == 0);
}

static void test_allowlist_refuses_other_register_wrong_endpoint_and_longer_packet(void)
{
    const uint8_t other_reg[] = {0x02, 0x10, 0x01, 0x01, 0x22}; /* FPGA reg 0x22: not readable */
    const uint8_t longer[] = {0x02, 0x10, 0x01, 0x01, 0x00, 0x00};
    const uint8_t p1[] = {0x02, 0x10, 0x01, 0x01, 0x00};
    const char *id = NULL;
    CHECK(!rs_allowlist_check(0x01, other_reg, sizeof other_reg, &id));
    CHECK(!rs_allowlist_check(0x01, longer, sizeof longer, &id));
    CHECK(!rs_allowlist_check(0x02, p1, sizeof p1, &id));
}

static void test_allowlist_refuses_forbidden_opcodes(void)
{
    const uint8_t ops[] = {0x05, 0x06, 0x07, 0x08, 0x09, 0x0D, 0x0E, 0x15, 0x16};
    for (size_t i = 0; i < sizeof ops; i++) {
        uint8_t pkt[6] = {ops[i], 0, 0, 0, 0, 0};
        const char *id = NULL;
        CHECK(!rs_allowlist_check(0x01, pkt, sizeof pkt, &id));
    }
}

static void test_transcript_round_trip(void)
{
    rs_tr_entry e = {0}, back = {0};
    e.is_in = true;
    e.ep = 0x81;
    e.len = 1024;
    e.status = RS_OK;
    e.transferred = 1;
    e.data[0] = 0x2a;
    e.data_len = 1;
    char buf[4096];
    FILE *f = tmpfile();
    CHECK(f != NULL);
    if (!f) return;
    rs_tr_write(f, &e);
    rewind(f);
    CHECK(fgets(buf, sizeof buf, f) != NULL);
    fclose(f);
    CHECK(rs_tr_parse_line(buf, &back) == 1);
    CHECK(back.is_in && back.ep == 0x81 && back.len == 1024 && back.transferred == 1);
    CHECK(back.data_len == 1 && back.data[0] == 0x2a);
}

static void test_transcript_comment_and_garbage(void)
{
    rs_tr_entry e;
    CHECK(rs_tr_parse_line("# 2026-11-19 open", &e) == 0);
    CHECK(rs_tr_parse_line("", &e) == 0);
    CHECK(rs_tr_parse_line("OUT ep=zz len=1", &e) == -1);
}

static const char *VERSION_REPLAY =
    "# recorded probe\n"
    "OUT ep=0x01 len=5 data=0210010100 status=OK transferred=5\n"
    "IN ep=0x81 cap=1024 status=OK transferred=1 data=17\n";

static void test_fpga_version_read_from_replay(void)
{
    rs_transport *t = rs_replay_open_mem(VERSION_REPLAY);
    CHECK(t != NULL);
    if (!t) return;
    uint8_t v = 0;
    CHECK(rs_fpga_read_version(t, &v) == RS_OK);
    CHECK(v == 0x17);
    t->close(t);
}

static void test_fpga_version_read_fails_on_empty_reply(void)
{
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0210010100 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=0 data=\n");
    CHECK(t != NULL);
    if (!t) return;
    uint8_t v = 0;
    CHECK(rs_fpga_read_version(t, &v) == RS_ERR_IO);
    t->close(t);
}

static void test_fpga_version_read_propagates_timeout(void)
{
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0210010100 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=TIMEOUT transferred=0 data=\n");
    CHECK(t != NULL);
    if (!t) return;
    uint8_t v = 0;
    CHECK(rs_fpga_read_version(t, &v) == RS_ERR_TIMEOUT);
    t->close(t);
}

static void test_replay_detects_mismatched_packet(void)
{
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0210010106 status=OK transferred=5\n");
    CHECK(t != NULL);
    if (!t) return;
    const uint8_t p1[] = {0x02, 0x10, 0x01, 0x01, 0x00};
    CHECK(t->bulk_out(t, 0x01, p1, sizeof p1, NULL, 1000) == RS_ERR_MISMATCH);
    t->close(t);
}

static void test_allowlist_accepts_p2_adv7604_id_read(void)
{
    const uint8_t p2[] = {0x02, 0x20, 0x01, 0x01, 0xFB};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, p2, sizeof p2, &id));
    CHECK(id && strcmp(id, "P2") == 0);
}

static void test_adv7604_id_read_from_replay(void)
{
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=02200101fb status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=68\n");
    CHECK(t != NULL);
    if (!t) return;
    uint8_t v = 0;
    CHECK(rs_adv7604_read_id(t, &v) == RS_OK);
    CHECK(v == 0x68);
    t->close(t);
}

/* Fixture: the first real probe transcript from the card (2026-11-19). */
static void test_recorded_probe_replays(void)
{
    rs_transport *t = rs_replay_open_mem(
        "# ripsawctl probe\n"
        "# 2026-11-19T22:34:06.264 allowlist P1\n"
        "OUT ep=0x01 len=5 data=0210010100 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=64\n");
    CHECK(t != NULL);
    if (!t) return;
    uint8_t v = 0;
    CHECK(rs_fpga_read_version(t, &v) == RS_OK);
    CHECK(v == 0x64);
    t->close(t);
}

static void test_allowlist_accepts_pca9539a_register_reads(void)
{
    const uint8_t regs[] = {0x00, 0x01, 0x02, 0x03, 0x06, 0x07};
    for (size_t i = 0; i < sizeof regs; i++) {
        const uint8_t pkt[] = {0x02, 0x74, 0x01, 0x01, regs[i]};
        const char *id = NULL;
        CHECK(rs_allowlist_check(0x01, pkt, sizeof pkt, &id));
        CHECK(id && strncmp(id, "P3", 2) == 0);
    }
}

static void test_allowlist_refuses_pca9539a_polarity_register_read(void)
{
    const uint8_t pkt[] = {0x02, 0x74, 0x01, 0x01, 0x04};
    const char *id = NULL;
    CHECK(!rs_allowlist_check(0x01, pkt, sizeof pkt, &id));
}

static void test_generic_i2c_read8_from_replay(void)
{
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0274010106 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=ff\n");
    CHECK(t != NULL);
    if (!t) return;
    uint8_t v = 0;
    CHECK(rs_i2c_read8(t, 0xE8, 0x06, &v) == RS_OK);
    CHECK(v == 0xff);
    t->close(t);
}

static void test_i2c_write_encodes_pca9539a_output_write(void)
{
    uint8_t out[16];
    int n = rs_encode_i2c_write(0xE8, 0x02, (const uint8_t[]){0x33}, 1, 0, out, sizeof out);
    const uint8_t expect[] = {0x01, 0x74, 0x01, 0x02, 0x33};
    CHECK(n == 5 && memcmp(out, expect, 5) == 0);
}

static void test_i2c_write_refuses_eeprom_and_bad_args(void)
{
    uint8_t out[16];
    CHECK(rs_encode_i2c_write(0xA0, 0x00, (const uint8_t[]){0}, 1, 0, out, sizeof out) == -1);
    CHECK(rs_encode_i2c_write(0xE8, 0x02, NULL, 1, 0, out, sizeof out) == -1);
    CHECK(rs_encode_i2c_write(0xE8, 0x02, (const uint8_t[]){0}, 0, 0, out, sizeof out) == -1);
    CHECK(rs_encode_i2c_write(0xE8, 0x02, (const uint8_t[]){0}, 1, 0, out, 4) == -1);
}

static void test_allowlist_accepts_w1_w2_only(void)
{
    const uint8_t w1[] = {0x01, 0x74, 0x01, 0x02, 0x33};
    const uint8_t w2[] = {0x01, 0x74, 0x01, 0x02, 0x32};
    const uint8_t other[] = {0x01, 0x74, 0x01, 0x02, 0x30};
    const uint8_t cfg[] = {0x01, 0x74, 0x01, 0x06, 0xff};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, w1, sizeof w1, &id) && strcmp(id, "W1") == 0);
    CHECK(rs_allowlist_check(0x01, w2, sizeof w2, &id) && strcmp(id, "W2") == 0);
    CHECK(!rs_allowlist_check(0x01, other, sizeof other, &id));
    CHECK(!rs_allowlist_check(0x01, cfg, sizeof cfg, &id));
}

static void test_release_receiver_reset_happy_path(void)
{
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0274010106 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=00\n"
        "OUT ep=0x01 len=5 data=0274010102 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=31\n"
        "OUT ep=0x01 len=5 data=0174010233 status=OK transferred=5\n"
        "OUT ep=0x01 len=5 data=0174010232 status=OK transferred=5\n"
        "OUT ep=0x01 len=5 data=0274010102 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=32\n");
    CHECK(t != NULL);
    if (!t) return;
    CHECK(rs_release_receiver_reset(t) == RS_OK);
    t->close(t);
}

static void test_release_receiver_reset_refuses_unexpected_state(void)
{
    /* Output register is 0x30, not the measured 0x31: nothing may be written. */
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0274010106 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=00\n"
        "OUT ep=0x01 len=5 data=0274010102 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=30\n");
    CHECK(t != NULL);
    if (!t) return;
    CHECK(rs_release_receiver_reset(t) == RS_ERR_STATE);
    t->close(t);
}

static void test_release_receiver_reset_refuses_when_pins_are_inputs(void)
{
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0274010106 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=ff\n");
    CHECK(t != NULL);
    if (!t) return;
    CHECK(rs_release_receiver_reset(t) == RS_ERR_STATE);
    t->close(t);
}

static void test_release_receiver_reset_reports_failed_readback(void)
{
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0274010106 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=00\n"
        "OUT ep=0x01 len=5 data=0274010102 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=31\n"
        "OUT ep=0x01 len=5 data=0174010233 status=OK transferred=5\n"
        "OUT ep=0x01 len=5 data=0174010232 status=OK transferred=5\n"
        "OUT ep=0x01 len=5 data=0274010102 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=31\n");
    CHECK(t != NULL);
    if (!t) return;
    CHECK(rs_release_receiver_reset(t) == RS_ERR_STATE);
    t->close(t);
}

static void test_allowlist_accepts_w3_w5_reset_pulse_bytes(void)
{
    const uint8_t hi[] = {0x01, 0x74, 0x01, 0x02, 0x72};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, hi, sizeof hi, &id) && strcmp(id, "W3/W5") == 0);
}

static const char *PULSE_OK =
    "OUT ep=0x01 len=5 data=0274010106 status=OK transferred=5\n"
    "IN ep=0x81 cap=1024 status=OK transferred=1 data=00\n"
    "OUT ep=0x01 len=5 data=0274010102 status=OK transferred=5\n"
    "IN ep=0x81 cap=1024 status=OK transferred=1 data=32\n"
    "OUT ep=0x01 len=5 data=0174010272 status=OK transferred=5\n"
    "OUT ep=0x01 len=5 data=0174010232 status=OK transferred=5\n"
    "OUT ep=0x01 len=5 data=0174010272 status=OK transferred=5\n"
    "OUT ep=0x01 len=5 data=0274010102 status=OK transferred=5\n"
    "IN ep=0x81 cap=1024 status=OK transferred=1 data=72\n";

static void test_reset_pulse_happy_path(void)
{
    rs_transport *t = rs_replay_open_mem(PULSE_OK);
    CHECK(t != NULL);
    if (!t) return;
    CHECK(rs_pulse_receiver_reset(t) == RS_OK);
    t->close(t);
}

static void test_reset_pulse_refuses_unexpected_output_state(void)
{
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0274010106 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=00\n"
        "OUT ep=0x01 len=5 data=0274010102 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=31\n");
    CHECK(t != NULL);
    if (!t) return;
    CHECK(rs_pulse_receiver_reset(t) == RS_ERR_STATE);
    t->close(t);
}

static void test_reset_pulse_reports_failed_readback(void)
{
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0274010106 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=00\n"
        "OUT ep=0x01 len=5 data=0274010102 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=32\n"
        "OUT ep=0x01 len=5 data=0174010272 status=OK transferred=5\n"
        "OUT ep=0x01 len=5 data=0174010232 status=OK transferred=5\n"
        "OUT ep=0x01 len=5 data=0174010272 status=OK transferred=5\n"
        "OUT ep=0x01 len=5 data=0274010102 status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=32\n");
    CHECK(t != NULL);
    if (!t) return;
    CHECK(rs_pulse_receiver_reset(t) == RS_ERR_STATE);
    t->close(t);
}

static void test_allowlist_read_pattern_accepts_any_adv7604_io_and_hdmi_register(void)
{
    const uint8_t io_6a[] = {0x02, 0x20, 0x01, 0x01, 0x6A};
    const uint8_t hdmi_05[] = {0x02, 0x34, 0x01, 0x01, 0x05};
    const uint8_t hdmi_ff[] = {0x02, 0x34, 0x01, 0x01, 0xFF};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, io_6a, sizeof io_6a, &id) && strcmp(id, "R1") == 0);
    CHECK(rs_allowlist_check(0x01, hdmi_05, sizeof hdmi_05, &id) && strcmp(id, "R2") == 0);
    CHECK(rs_allowlist_check(0x01, hdmi_ff, sizeof hdmi_ff, &id) && strcmp(id, "R2") == 0);
}

static void test_allowlist_read_pattern_accepts_repeater_and_edid_maps(void)
{
    const uint8_t rep_77[] = {0x02, 0x32, 0x01, 0x01, 0x77};
    const uint8_t edid_00[] = {0x02, 0x36, 0x01, 0x01, 0x00};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, rep_77, sizeof rep_77, &id) && strcmp(id, "R3") == 0);
    CHECK(rs_allowlist_check(0x01, edid_00, sizeof edid_00, &id) && strcmp(id, "R4") == 0);
}

static void test_allowlist_read_pattern_accepts_cp_and_afe_maps(void)
{
    const uint8_t cp_cf[] = {0x02, 0x22, 0x01, 0x01, 0xCF};
    const uint8_t afe_01[] = {0x02, 0x26, 0x01, 0x01, 0x01};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, cp_cf, sizeof cp_cf, &id) && strcmp(id, "R5") == 0);
    CHECK(rs_allowlist_check(0x01, afe_01, sizeof afe_01, &id) && strcmp(id, "R6") == 0);
}

static void test_allowlist_read_pattern_refuses_other_shapes_and_maps(void)
{
    const uint8_t two_bytes[] = {0x02, 0x20, 0x01, 0x02, 0x6A};    /* rlen 2 */
    const uint8_t wlen2[] = {0x02, 0x20, 0x02, 0x01, 0x6A, 0x00}; /* wlen 2 */
    const uint8_t unknown_map[] = {0x02, 0x37, 0x01, 0x01, 0x00};  /* 0x6E: no such map */
    const uint8_t bus1[] = {0x04, 0x20, 0x01, 0x01, 0x6A};         /* opcode 0x04 */
    const uint8_t io_write[] = {0x01, 0x20, 0x01, 0x6A, 0x00};     /* a write, not a read */
    const char *id = NULL;
    CHECK(!rs_allowlist_check(0x01, two_bytes, sizeof two_bytes, &id));
    CHECK(!rs_allowlist_check(0x01, wlen2, sizeof wlen2, &id));
    CHECK(!rs_allowlist_check(0x01, unknown_map, sizeof unknown_map, &id));
    CHECK(!rs_allowlist_check(0x01, bus1, sizeof bus1, &id));
    CHECK(!rs_allowlist_check(0x01, io_write, sizeof io_write, &id));
}

/* Synthetic EDID (not the Razer one): base block + CEA extension with an
 * HDMI vendor block at extension offset 4, physical address 1.0.0.0. */
static void make_test_edid(uint8_t e[256])
{
    memset(e, 0, 256);
    const uint8_t hdr[8] = {0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00};
    memcpy(e, hdr, 8);
    e[126] = 1; /* one extension */
    uint8_t *x = e + 128;
    x[0] = 0x02; x[1] = 0x03;
    x[4] = 0x65;               /* tag 3 (vendor), length 5 */
    x[5] = 0x03; x[6] = 0x0c; x[7] = 0x00; /* OUI 00-0C-03, little endian */
    x[8] = 0x10; x[9] = 0x00;  /* physical address 1.0.0.0 */
    x[2] = 10;                 /* DTDs start after the data block */
    for (int blk = 0; blk < 2; blk++) {
        unsigned sum = 0;
        for (int i = 0; i < 127; i++) sum += e[blk * 128 + i];
        e[blk * 128 + 127] = (uint8_t)(256u - (sum & 0xffu));
    }
}

static void test_edid_spa_location_finds_hdmi_vendor_block(void)
{
    uint8_t e[256];
    make_test_edid(e);
    CHECK(rs_edid_spa_location(e) == 128 + 8);
}

static void test_edid_spa_location_rejects_edid_without_vendor_block(void)
{
    uint8_t e[256];
    make_test_edid(e);
    e[128 + 5] = 0x00; /* break the OUI */
    CHECK(rs_edid_spa_location(e) == -1);
}

static void test_edid_batch_layout(void)
{
    uint8_t e[256];
    make_test_edid(e);
    static rs_batch b;
    CHECK(rs_build_edid_batch(e, 0x72, &b) == 0);
    /* SPA location, 256 EDID bytes, enable, poll, HPD high, sleep, HPD low */
    CHECK(b.n == 1 + 256 + 1 + 1 + 1 + 1 + 1);
    const uint8_t spa[] = {0x01, 0x32, 0x01, 0x76, 0x88};
    CHECK(b.step[0].kind == RS_STEP_WRITE && b.step[0].len == 5 && memcmp(b.step[0].pkt, spa, 5) == 0);
    const uint8_t e1[] = {0x01, 0x36, 0x01, 0x01, 0xff};
    CHECK(b.step[2].kind == RS_STEP_WRITE && memcmp(b.step[2].pkt, e1, 5) == 0);
    const uint8_t last[] = {0x01, 0x36, 0x01, 0xff, e[255]};
    CHECK(memcmp(b.step[256].pkt, last, 5) == 0);
    const uint8_t en[] = {0x01, 0x32, 0x01, 0x77, 0x01};
    CHECK(memcmp(b.step[257].pkt, en, 5) == 0);
    CHECK(b.step[258].kind == RS_STEP_POLL && b.step[258].addr8 == 0x64 && b.step[258].reg == 0x7d &&
          b.step[258].mask == 0x01 && b.step[258].ms == 1000);
    const uint8_t hpd_hi[] = {0x01, 0x74, 0x01, 0x02, 0x76};
    const uint8_t hpd_lo[] = {0x01, 0x74, 0x01, 0x02, 0x72};
    CHECK(memcmp(b.step[259].pkt, hpd_hi, 5) == 0);
    CHECK(b.step[260].kind == RS_STEP_SLEEP && b.step[260].ms == 100);
    CHECK(memcmp(b.step[261].pkt, hpd_lo, 5) == 0);
}

static void test_edid_batch_refuses_bad_inputs(void)
{
    uint8_t e[256];
    make_test_edid(e);
    static rs_batch b;
    CHECK(rs_build_edid_batch(e, 0x76, &b) == -1); /* hot-plug pin already high */
    e[127] ^= 1;                                     /* bad checksum */
    CHECK(rs_build_edid_batch(e, 0x72, &b) == -1);
    make_test_edid(e);
    e[0] = 0x01;                                     /* bad header */
    CHECK(rs_build_edid_batch(e, 0x72, &b) == -1);
}

static void test_allowlist_refuses_edid_ram_writes_without_image(void)
{
    rs_allowlist_set_edid(NULL);
    const uint8_t pkt[] = {0x01, 0x36, 0x01, 0x00, 0x00};
    const char *id = NULL;
    CHECK(!rs_allowlist_check(0x01, pkt, sizeof pkt, &id));
}

static void test_allowlist_edid_ram_writes_must_match_image(void)
{
    uint8_t e[256];
    make_test_edid(e);
    rs_allowlist_set_edid(e);
    const uint8_t good[] = {0x01, 0x36, 0x01, 0x01, e[1]};
    const uint8_t bad[] = {0x01, 0x36, 0x01, 0x01, (uint8_t)(e[1] ^ 0x01)};
    const uint8_t last[] = {0x01, 0x36, 0x01, 0xff, e[255]};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, good, sizeof good, &id) && strcmp(id, "E-EDID") == 0);
    CHECK(rs_allowlist_check(0x01, last, sizeof last, &id));
    CHECK(!rs_allowlist_check(0x01, bad, sizeof bad, &id));
    rs_allowlist_set_edid(NULL);
    CHECK(!rs_allowlist_check(0x01, good, sizeof good, &id));
}

static void test_allowlist_batch_e_fixed_packets(void)
{
    const uint8_t spa[] = {0x01, 0x32, 0x01, 0x76, 0x9f};
    const uint8_t en[] = {0x01, 0x32, 0x01, 0x77, 0x01};
    const uint8_t hpd[] = {0x01, 0x74, 0x01, 0x02, 0x76};
    const uint8_t other_spa[] = {0x01, 0x32, 0x01, 0x76, 0xac};
    const uint8_t all_ports[] = {0x01, 0x32, 0x01, 0x77, 0x0f};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, spa, sizeof spa, &id) && strcmp(id, "E-SPA") == 0);
    CHECK(rs_allowlist_check(0x01, en, sizeof en, &id) && strcmp(id, "E-EN") == 0);
    CHECK(rs_allowlist_check(0x01, hpd, sizeof hpd, &id) && strcmp(id, "E-HPD") == 0);
    CHECK(!rs_allowlist_check(0x01, other_spa, sizeof other_spa, &id));
    CHECK(!rs_allowlist_check(0x01, all_ports, sizeof all_ports, &id));
}

static void test_run_batch_sends_writes_and_polls_until_bit_set(void)
{
    static rs_batch b;
    memset(&b, 0, sizeof b);
    b.step[0].kind = RS_STEP_WRITE; b.step[0].len = 5;
    memcpy(b.step[0].pkt, (const uint8_t[]){0x01, 0x32, 0x01, 0x77, 0x01}, 5);
    b.step[1].kind = RS_STEP_POLL; b.step[1].addr8 = 0x64; b.step[1].reg = 0x7d; b.step[1].mask = 0x01; b.step[1].ms = 50;
    b.step[2].kind = RS_STEP_SLEEP; b.step[2].ms = 1;
    b.n = 3;
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0132017701 status=OK transferred=5\n"
        "OUT ep=0x01 len=5 data=023201017d status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=00\n"
        "OUT ep=0x01 len=5 data=023201017d status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=01\n");
    CHECK(t != NULL);
    if (!t) return;
    size_t failed = 99;
    CHECK(rs_run_batch(t, &b, &failed) == RS_OK);
    t->close(t);
}

static void test_run_batch_stops_at_first_failure(void)
{
    static rs_batch b;
    memset(&b, 0, sizeof b);
    for (int i = 0; i < 2; i++) {
        b.step[i].kind = RS_STEP_WRITE; b.step[i].len = 5;
        memcpy(b.step[i].pkt, (const uint8_t[]){0x01, 0x32, 0x01, 0x77, 0x01}, 5);
    }
    b.n = 2;
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0132017701 status=TIMEOUT transferred=0\n");
    CHECK(t != NULL);
    if (!t) return;
    size_t failed = 99;
    CHECK(rs_run_batch(t, &b, &failed) == RS_ERR_TIMEOUT);
    CHECK(failed == 0);
    t->close(t);
}

static void test_run_batch_poll_times_out(void)
{
    static rs_batch b;
    memset(&b, 0, sizeof b);
    b.step[0].kind = RS_STEP_POLL; b.step[0].addr8 = 0x64; b.step[0].reg = 0x7d; b.step[0].mask = 0x01; b.step[0].ms = 2;
    b.n = 1;
    char text[4096] = "";
    for (int i = 0; i < 10; i++)
        strcat(text, "OUT ep=0x01 len=5 data=023201017d status=OK transferred=5\n"
                     "IN ep=0x81 cap=1024 status=OK transferred=1 data=00\n");
    rs_transport *t = rs_replay_open_mem(text);
    CHECK(t != NULL);
    if (!t) return;
    size_t failed = 99;
    CHECK(rs_run_batch(t, &b, &failed) == RS_ERR_TIMEOUT);
    CHECK(failed == 0);
    t->close(t);
}

static void test_rmw_registers_lists_distinct_registers_in_order(void)
{
    const rs_rmw ops[] = {{0x40, 0x0c, 0x20, 0x00, ""}, {0x68, 0x01, 0x08, 0x00, ""}, {0x40, 0x0c, 0x02, 0x02, ""}};
    rs_regval r[4];
    CHECK(rs_rmw_registers(ops, 3, r, 4) == 2);
    CHECK(r[0].addr8 == 0x40 && r[0].reg == 0x0c && r[1].addr8 == 0x68 && r[1].reg == 0x01);
    CHECK(rs_rmw_registers(ops, 3, r, 1) == -1);
}

static void test_plan_rmw_applies_in_sequence_and_skips_noops(void)
{
    /* IO 0x0C: 0x60 -> clear bit 5 -> 0x40 -> set bit 1 -> 0x42 (Linux "power up part"). */
    const rs_rmw ops[] = {
        {0x40, 0x0c, 0x20, 0x00, "power up"},
        {0x40, 0x0c, 0x02, 0x02, "power down VDP"},
        {0x68, 0x01, 0x08, 0x08, "no-op: bit already set"},
    };
    const rs_regval init[] = {{0x40, 0x0c, 0x60}, {0x68, 0x01, 0x78}};
    static rs_batch b;
    CHECK(rs_plan_rmw(ops, 3, init, 2, &b) == 0);
    CHECK(b.n == 2);
    const uint8_t w0[] = {0x01, 0x20, 0x01, 0x0c, 0x40};
    const uint8_t w1[] = {0x01, 0x20, 0x01, 0x0c, 0x42};
    CHECK(memcmp(b.step[0].pkt, w0, 5) == 0 && memcmp(b.step[1].pkt, w1, 5) == 0);
}

static void test_plan_rmw_refuses_missing_initial_value(void)
{
    const rs_rmw ops[] = {{0x44, 0xcf, 0xff, 0x01, ""}};
    const rs_regval init[] = {{0x40, 0x0c, 0x60}};
    static rs_batch b;
    CHECK(rs_plan_rmw(ops, 1, init, 1, &b) == -1);
}

static void test_batch_p_plan_reproduces_the_approved_packets(void)
{
    static rs_batch b;
    CHECK(rs_plan_rmw(RS_BATCH_P, RS_BATCH_P_COUNT, RS_BATCH_P_EXPECTED_INIT,
                      RS_BATCH_P_EXPECTED_INIT_COUNT, &b) == 0);
    CHECK(b.n == RS_BATCH_P_APPROVED_COUNT);
    int same = b.n == RS_BATCH_P_APPROVED_COUNT;
    for (size_t i = 0; same && i < b.n; i++)
        same = b.step[i].len == 5 && memcmp(b.step[i].pkt, RS_BATCH_P_APPROVED[i], 5) == 0;
    CHECK(same);
}

static void test_allowlist_accepts_every_approved_batch_p_packet(void)
{
    int all = 1;
    for (size_t i = 0; i < RS_BATCH_P_APPROVED_COUNT; i++) {
        const char *id = NULL;
        all &= rs_allowlist_check(0x01, RS_BATCH_P_APPROVED[i], 5, &id) && strncmp(id, "P-", 2) == 0;
    }
    CHECK(all);
}

static void test_allowlist_refuses_near_misses_of_batch_p(void)
{
    const uint8_t power_off[] = {0x01, 0x20, 0x01, 0x0c, 0x60};  /* back to power-down */
    const uint8_t all_term[] = {0x01, 0x34, 0x01, 0x01, 0x00};   /* termination on all ports */
    const uint8_t bcaps[] = {0x01, 0x32, 0x01, 0x40, 0x00};      /* other BCAPS value */
    const char *id = NULL;
    CHECK(!rs_allowlist_check(0x01, power_off, 5, &id));
    CHECK(!rs_allowlist_check(0x01, all_term, 5, &id));
    CHECK(!rs_allowlist_check(0x01, bcaps, 5, &id));
}

static void test_allowlist_accepts_driver_observed_fpga_reads_only(void)
{
    const uint8_t r05[] = {0x02, 0x10, 0x01, 0x01, 0x05};
    const uint8_t r06[] = {0x02, 0x10, 0x01, 0x01, 0x06};
    const uint8_t r08[] = {0x02, 0x10, 0x01, 0x01, 0x09};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, r05, 5, &id) && strcmp(id, "P4") == 0);
    CHECK(rs_allowlist_check(0x01, r06, 5, &id) && strcmp(id, "P5") == 0);
    CHECK(!rs_allowlist_check(0x01, r08, 5, &id));
}

static void test_fpga_stream_batch_layout(void)
{
    static rs_batch b;
    CHECK(rs_build_fpga_stream_batch(0x00, 64, 65536, &b) == 0);
    CHECK(b.n == 8);
    const uint8_t fmt[] = {0x01, 0x10, 0x01, 0x06, 0x00};
    const uint8_t res[] = {0x01, 0x10, 0x01, 0x01, 0x0c};
    const uint8_t fr[] = {0x01, 0x10, 0x01, 0x02, 0x00};
    const uint8_t work[] = {0x01, 0x10, 0x01, 0x05, 0x02};
    const uint8_t start[] = {0x01, 0x10, 0x01, 0x08, 0x03};
    const uint8_t stop[] = {0x01, 0x10, 0x01, 0x08, 0x01};
    CHECK(memcmp(b.step[0].pkt, fmt, 5) == 0);
    CHECK(memcmp(b.step[1].pkt, res, 5) == 0);
    CHECK(memcmp(b.step[2].pkt, fr, 5) == 0);
    CHECK(memcmp(b.step[3].pkt, work, 5) == 0);
    CHECK(memcmp(b.step[4].pkt, start, 5) == 0);
    CHECK(b.step[5].kind == RS_STEP_SLEEP && b.step[5].ms == 100);
    CHECK(b.step[6].kind == RS_STEP_STREAM && b.step[6].count == 64 && b.step[6].size == 65536);
    CHECK(b.step[7].kind == RS_STEP_WRITE && memcmp(b.step[7].pkt, stop, 5) == 0);
}

static void test_fpga_stream_batch_keeps_other_sys_ctl_bits_and_limits_reads(void)
{
    static rs_batch b;
    CHECK(rs_build_fpga_stream_batch(0x41, 1, 65536, &b) == 0);
    CHECK(b.step[3].pkt[4] == 0x43);
    CHECK(rs_build_fpga_stream_batch(0x00, 0, 65536, &b) == -1);
    CHECK(rs_build_fpga_stream_batch(0x00, 1025, 65536, &b) == -1);
    CHECK(rs_build_fpga_stream_batch(0x00, 1, 0, &b) == -1);
    CHECK(rs_build_fpga_stream_batch(0x00, 1, (size_t)4 << 20, &b) == -1);
}

typedef struct { size_t bytes, calls, failures; } sink_count;
static void count_sink(void *ctx, const uint8_t *data, size_t len, int status)
{
    (void)data;
    sink_count *c = ctx;
    c->calls++;
    c->bytes += len;
    if (status != RS_OK) c->failures++;
}

static void test_run_batch_ex_streams_and_always_sends_stop(void)
{
    static rs_batch b;
    CHECK(rs_build_fpga_stream_batch(0x00, 2, 16, &b) == 0);
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0110010600 status=OK transferred=5\n"
        "OUT ep=0x01 len=5 data=011001010c status=OK transferred=5\n"
        "OUT ep=0x01 len=5 data=0110010200 status=OK transferred=5\n"
        "OUT ep=0x01 len=5 data=0110010502 status=OK transferred=5\n"
        "OUT ep=0x01 len=5 data=0110010803 status=OK transferred=5\n"
        "IN ep=0x83 cap=16 status=OK transferred=4 data=00ffffc0\n"
        "IN ep=0x83 cap=16 status=TIMEOUT transferred=0 data=\n"
        "OUT ep=0x01 len=5 data=0110010801 status=OK transferred=5\n");
    CHECK(t != NULL);
    if (!t) return;
    sink_count c = {0, 0, 0};
    size_t failed = 99;
    CHECK(rs_run_batch_ex(t, &b, &failed, count_sink, &c) == RS_OK);
    CHECK(c.calls == 2 && c.bytes == 4 && c.failures == 1);
    t->close(t);
}

static void test_allowlist_accepts_batch_f_packets_only(void)
{
    const uint8_t ok[][5] = {
        {0x01, 0x10, 0x01, 0x06, 0x00}, {0x01, 0x10, 0x01, 0x01, 0x0c}, {0x01, 0x10, 0x01, 0x02, 0x00},
        {0x01, 0x10, 0x01, 0x05, 0x02}, {0x01, 0x10, 0x01, 0x08, 0x03}, {0x01, 0x10, 0x01, 0x08, 0x01},
    };
    int all = 1;
    for (size_t i = 0; i < sizeof ok / sizeof ok[0]; i++) {
        const char *id = NULL;
        all &= rs_allowlist_check(0x01, ok[i], 5, &id) && strncmp(id, "F-", 2) == 0;
    }
    CHECK(all);
    const uint8_t rgb[] = {0x01, 0x10, 0x01, 0x06, 0x08};
    const uint8_t pattern[] = {0x01, 0x10, 0x01, 0x08, 0x00};
    const uint8_t led[] = {0x01, 0x10, 0x01, 0x87, 0x03};
    const char *id = NULL;
    CHECK(!rs_allowlist_check(0x01, rgb, 5, &id));
    CHECK(!rs_allowlist_check(0x01, pattern, 5, &id));
    CHECK(rs_allowlist_check(0x01, led, 5, &id) && strcmp(id, "L2") == 0); /* allowed since batch L2 (2026-11-20) */
}

static void test_allowlist_accepts_approved_vx8897_reads_only(void)
{
    const uint8_t r8a[] = {0x02, 0x18, 0x01, 0x01, 0x8a};
    const uint8_t r0d[] = {0x02, 0x18, 0x01, 0x01, 0x0d};
    const uint8_t r6e[] = {0x02, 0x18, 0x01, 0x01, 0x6e}; /* above R11's range (0x00-0x6D) */
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, r8a, 5, &id) && strcmp(id, "P6") == 0);
    CHECK(rs_allowlist_check(0x01, r0d, 5, &id) && strcmp(id, "P7") == 0);
    CHECK(!rs_allowlist_check(0x01, r6e, 5, &id));
}

static void test_v1_batch_from_power_on_values(void)
{
    static rs_batch b;
    CHECK(rs_build_v1_batch(0xCF, 0x89, &b) == 0);
    const uint8_t w0[] = {0x01, 0x74, 0x01, 0x03, 0x4f};
    const uint8_t w1[] = {0x01, 0x74, 0x01, 0x07, 0x09};
    CHECK(b.n == 2 && memcmp(b.step[0].pkt, w0, 5) == 0 && memcmp(b.step[1].pkt, w1, 5) == 0);
    CHECK(rs_build_v1_batch(0x4F, 0x09, &b) == 0 && b.n == 0); /* already done: nothing to send */
}

static void test_v2_batch_layout(void)
{
    static rs_batch b;
    CHECK(rs_build_v2_batch(0x72, 0x00, 0x00, &b) == 0);
    /* pin 4 low, 1 ms, high, 1 ms, expect 8A, write 8A, expect 0D, write 0D */
    CHECK(b.n == 8);
    const uint8_t lo[] = {0x01, 0x74, 0x01, 0x02, 0x62};
    const uint8_t hi[] = {0x01, 0x74, 0x01, 0x02, 0x72};
    const uint8_t w8a[] = {0x01, 0x18, 0x01, 0x8a, 0x02};
    const uint8_t w0d[] = {0x01, 0x18, 0x01, 0x0d, 0x80};
    CHECK(memcmp(b.step[0].pkt, lo, 5) == 0 && b.step[1].kind == RS_STEP_SLEEP && b.step[1].ms == 1);
    CHECK(memcmp(b.step[2].pkt, hi, 5) == 0 && b.step[3].kind == RS_STEP_SLEEP);
    CHECK(b.step[4].kind == RS_STEP_EXPECT && b.step[4].addr8 == 0x30 && b.step[4].reg == 0x8a && b.step[4].value == 0x00);
    CHECK(memcmp(b.step[5].pkt, w8a, 5) == 0);
    CHECK(b.step[6].kind == RS_STEP_EXPECT && b.step[6].reg == 0x0d && b.step[6].value == 0x00);
    CHECK(memcmp(b.step[7].pkt, w0d, 5) == 0);
    CHECK(rs_build_v2_batch(0x62, 0, 0, &b) == -1); /* pin 4 must start high (VX8897 not in reset) */
    CHECK(rs_build_v2_batch(0x7A, 0, 0, &b) == -1); /* pin 3 must be 0 (mode line) */
}

static void test_run_batch_expect_step_stops_on_mismatch(void)
{
    static rs_batch b;
    CHECK(rs_build_v2_batch(0x72, 0x00, 0x00, &b) == 0);
    rs_transport *t = rs_replay_open_mem(
        "OUT ep=0x01 len=5 data=0174010262 status=OK transferred=5\n"
        "OUT ep=0x01 len=5 data=0174010272 status=OK transferred=5\n"
        "OUT ep=0x01 len=5 data=021801018a status=OK transferred=5\n"
        "IN ep=0x81 cap=1024 status=OK transferred=1 data=05\n");
    CHECK(t != NULL);
    if (!t) return;
    size_t failed = 99;
    CHECK(rs_run_batch(t, &b, &failed) == RS_ERR_STATE);
    CHECK(failed == 4);
    t->close(t);
}

static void test_allowlist_accepts_batch_v_packets_only(void)
{
    const uint8_t ok[][5] = {
        {0x01, 0x74, 0x01, 0x03, 0x4f}, {0x01, 0x74, 0x01, 0x07, 0x09},
        {0x01, 0x74, 0x01, 0x02, 0x62}, {0x01, 0x18, 0x01, 0x8a, 0x02}, {0x01, 0x18, 0x01, 0x0d, 0x80},
    };
    int all = 1;
    for (size_t i = 0; i < sizeof ok / sizeof ok[0]; i++) {
        const char *id = NULL;
        all &= rs_allowlist_check(0x01, ok[i], 5, &id) && strncmp(id, "V", 1) == 0;
    }
    CHECK(all);
    const uint8_t vx_other[] = {0x01, 0x18, 0x01, 0x8a, 0x00}; /* mode 2 value */
    const uint8_t cfg_all_out[] = {0x01, 0x74, 0x01, 0x07, 0x00};
    const char *id = NULL;
    CHECK(!rs_allowlist_check(0x01, vx_other, 5, &id));
    CHECK(!rs_allowlist_check(0x01, cfg_all_out, 5, &id));
}

static void test_allowlist_accepts_p8_and_live_idle(void)
{
    const uint8_t p8[] = {0x02, 0x10, 0x01, 0x01, 0x08};
    const uint8_t idle[] = {0x01, 0x10, 0x01, 0x05, 0x00};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, p8, 5, &id) && strcmp(id, "P8") == 0);
    CHECK(rs_allowlist_check(0x01, idle, 5, &id) && strcmp(id, "L-IDLE") == 0);
}

static void test_live_batch_never_writes_reg_08(void)
{
    static rs_batch b;
    CHECK(rs_build_live_batch(0x00, 1024, 65536, &b) == 0);
    CHECK(b.n == 7);
    const uint8_t fmt[] = {0x01, 0x10, 0x01, 0x06, 0x00};
    const uint8_t work[] = {0x01, 0x10, 0x01, 0x05, 0x02};
    const uint8_t idle[] = {0x01, 0x10, 0x01, 0x05, 0x00};
    CHECK(memcmp(b.step[0].pkt, fmt, 5) == 0);
    CHECK(memcmp(b.step[3].pkt, work, 5) == 0);
    CHECK(b.step[4].kind == RS_STEP_SLEEP && b.step[4].ms == 100);
    CHECK(b.step[5].kind == RS_STEP_STREAM && b.step[5].count == 1024);
    CHECK(memcmp(b.step[6].pkt, idle, 5) == 0);
    int touches08 = 0;
    for (size_t i = 0; i < b.n; i++)
        if (b.step[i].kind == RS_STEP_WRITE && b.step[i].pkt[1] == 0x10 && b.step[i].pkt[3] == 0x08) touches08 = 1;
    CHECK(!touches08);
    CHECK(rs_build_live_batch(0x00, 0, 65536, &b) == -1);
}

static void test_allowlist_accepts_flush_opcode_14_only_as_single_byte(void)
{
    const uint8_t one[] = {0x14};
    const uint8_t two[] = {0x14, 0x00};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, one, 1, &id) && strcmp(id, "R-FLUSH") == 0);
    CHECK(!rs_allowlist_check(0x01, two, 2, &id));
    CHECK(!rs_allowlist_check(0x02, one, 1, &id));
}

static void test_run_start_and_stop_follow_driver_restart_order(void)
{
    static rs_batch b;
    CHECK(rs_build_run_start(&b) == 0);
    /* fmt, res, fr, flush, 100, idle, 100, work, 100 */
    CHECK(b.n == 9);
    CHECK(b.step[3].kind == RS_STEP_WRITE && b.step[3].len == 1 && b.step[3].pkt[0] == 0x14);
    CHECK(b.step[4].kind == RS_STEP_SLEEP && b.step[4].ms == 100);
    const uint8_t idle[] = {0x01, 0x10, 0x01, 0x05, 0x00};
    const uint8_t work[] = {0x01, 0x10, 0x01, 0x05, 0x02};
    CHECK(memcmp(b.step[5].pkt, idle, 5) == 0 && memcmp(b.step[7].pkt, work, 5) == 0);
    CHECK(rs_build_run_stop(&b) == 0 && b.n == 2);
    CHECK(memcmp(b.step[0].pkt, idle, 5) == 0 && b.step[1].len == 1 && b.step[1].pkt[0] == 0x14);
}

static void test_allowlist_accepts_audio_format_and_p9(void)
{
    const uint8_t afmt[] = {0x01, 0x10, 0x01, 0x07, 0x0f};
    const uint8_t big[] = {0x01, 0x10, 0x01, 0x07, 0x00};
    const uint8_t p9[] = {0x02, 0x10, 0x01, 0x01, 0x07};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, afmt, 5, &id) && strcmp(id, "A-FMT") == 0);
    CHECK(rs_allowlist_check(0x01, p9, 5, &id) && strcmp(id, "P9") == 0);
    CHECK(!rs_allowlist_check(0x01, big, 5, &id));
}

static void test_allowlist_g1_and_gl730_read_pattern(void)
{
    const uint8_t g1[] = {0x01, 0x74, 0x01, 0x03, 0xcf};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, g1, 5, &id) && strcmp(id, "G1") == 0);
    int ok = 1;
    for (unsigned r = 0; r < 0x100; r++) {
        const uint8_t pkt[] = {0x02, 0x4a, 0x01, 0x01, (uint8_t)r};
        int expect = r <= 0x7f && r != 0x04 && !(r >= 0x62 && r <= 0x7d);
        int got = rs_allowlist_check(0x01, pkt, 5, &id);
        if (got != expect || (got && strcmp(id, "R7") != 0)) ok = 0;
    }
    CHECK(ok);
    const uint8_t gl_write[] = {0x01, 0x4a, 0x01, 0x06, 0x55}; /* not a G2 table pair */
    CHECK(!rs_allowlist_check(0x01, gl_write, 5, &id));
}

static void test_batch_g2_table_shape_and_allowlist(void)
{
    CHECK(RS_BATCH_G2_COUNT == 117);
    CHECK(RS_BATCH_G2[0][0] == 0x06 && RS_BATCH_G2[0][1] == 0xF1);     /* first table write */
    CHECK(RS_BATCH_G2[90][0] == 0x0B && RS_BATCH_G2[90][1] == 0x08);   /* first bit-field result */
    CHECK(RS_BATCH_G2[116][0] == 0x16 && RS_BATCH_G2[116][1] == 0x08); /* last */
    int all = 1, avoided = 1;
    for (size_t i = 0; i < RS_BATCH_G2_COUNT; i++) {
        const uint8_t pkt[] = {0x01, 0x4A, 0x01, RS_BATCH_G2[i][0], RS_BATCH_G2[i][1]};
        const char *id = NULL;
        all &= rs_allowlist_check(0x01, pkt, 5, &id) && (strcmp(id, "G2") == 0 || strncmp(id, "G4-", 3) == 0);
        uint8_t r = RS_BATCH_G2[i][0];
        if (r == 0x04 || (r >= 0x62 && r <= 0x7D)) avoided = 0;
    }
    CHECK(all);
    CHECK(avoided);
    const uint8_t other[] = {0x01, 0x4A, 0x01, 0x47, 0x7F}; /* a volume value not in the table */
    const char *id = NULL;
    CHECK(!rs_allowlist_check(0x01, other, 5, &id));
}

static void test_allowlist_g3_volume_zero(void)
{
    static const uint8_t regs[8] = {0x47, 0x48, 0x45, 0x46, 0x4F, 0x50, 0x4D, 0x4E};
    int all = 1;
    for (int i = 0; i < 8; i++) {
        const uint8_t pkt[] = {0x01, 0x4A, 0x01, regs[i], 0x00};
        const char *id = NULL;
        all &= rs_allowlist_check(0x01, pkt, 5, &id) && strcmp(id, "G3") == 0;
    }
    CHECK(all);
    CHECK(RS_BATCH_G3_COUNT == 8);
    const char *id = NULL;
    const uint8_t not_vol[] = {0x01, 0x4A, 0x01, 0x51, 0x00}; /* 0x51 is not a named volume register */
    CHECK(!rs_allowlist_check(0x01, not_vol, 5, &id));
    const uint8_t undo[] = {0x01, 0x4A, 0x01, 0x47, 0x01}; /* undo path stays G2 */
    CHECK(rs_allowlist_check(0x01, undo, 5, &id) && strcmp(id, "G2") == 0);
}

static void test_allowlist_r8_codec_bus1_reads(void)
{
    const char *id = NULL;
    int ok = 1;
    for (unsigned r = 0; r < 0x100; r++) {
        const uint8_t pkt[] = {0x04, 0x18, 0x01, 0x01, (uint8_t)r};
        int expect = r <= 0x6D;
        int got = rs_allowlist_check(0x01, pkt, 5, &id);
        if (got != expect || (got && strcmp(id, "R8") != 0)) ok = 0;
    }
    CHECK(ok);
    const uint8_t other_addr[] = {0x04, 0x4A, 0x01, 0x01, 0x00}; /* bus 1, not the codec */
    CHECK(!rs_allowlist_check(0x01, other_addr, 5, &id));
    const uint8_t bus1_write[] = {0x03, 0x18, 0x01, 0x00, 0x00}; /* bus-1 write */
    CHECK(!rs_allowlist_check(0x01, bus1_write, 5, &id));
    uint8_t enc[8];
    const uint8_t reg = 0x03;
    CHECK(rs_encode_i2c_read(0x30, &reg, 1, 1, 1, enc, sizeof enc) == 5 && enc[0] == 0x04 && enc[1] == 0x18);
    CHECK(rs_encode_i2c_read(0xA0, &reg, 1, 1, 1, enc, sizeof enc) < 0);
}

static void test_allowlist_r9_tx_main_map_reads(void)
{
    const char *id = NULL;
    int ok = 1;
    for (unsigned r = 0; r < 0x100; r++) {
        const uint8_t pkt[] = {0x02, 0x3D, 0x01, 0x01, (uint8_t)r};
        if (!rs_allowlist_check(0x01, pkt, 5, &id) || strcmp(id, "R9") != 0) ok = 0;
    }
    CHECK(ok);
    const uint8_t wr[] = {0x01, 0x3D, 0x01, 0x41, 0x50}; /* TX writes outside T1 stay refused */
    CHECK(!rs_allowlist_check(0x01, wr, 5, &id));
    const uint8_t two[] = {0x02, 0x3D, 0x01, 0x02, 0x00}; /* two-byte reads not covered */
    CHECK(!rs_allowlist_check(0x01, two, 5, &id));
}

static void test_batch_t1_table_and_allowlist(void)
{
    CHECK(RS_BATCH_T1_COUNT == 107);
    CHECK(RS_BATCH_T1[0][0] == 0x0A && RS_BATCH_T1[0][1] == 0x00);    /* first */
    CHECK(RS_BATCH_T1[21][0] == 0x41 && RS_BATCH_T1[21][1] == 0x10);  /* power-up */
    CHECK(RS_BATCH_T1[106][0] == 0x96 && RS_BATCH_T1[106][1] == 0x40); /* last */
    int latched = 0; /* every CSC high-byte write is followed by its low byte (0x1E -> 0x1F) */
    for (size_t i = 0; i + 1 < RS_BATCH_T1_COUNT; i++)
        if (RS_BATCH_T1[i][0] == 0x1E && RS_BATCH_T1[i][1] == 0x1A && RS_BATCH_T1[i + 1][0] == 0x1F && RS_BATCH_T1[i + 1][1] == 0x84) latched = 1;
    CHECK(latched);
    int all = 1;
    for (size_t i = 0; i < RS_BATCH_T1_COUNT; i++) {
        const uint8_t pkt[] = {0x01, 0x3D, 0x01, RS_BATCH_T1[i][0], RS_BATCH_T1[i][1]};
        const char *id = NULL;
        all &= rs_allowlist_check(0x01, pkt, 5, &id) && (strcmp(id, "T1") == 0 || strncmp(id, "T5-", 3) == 0);
    }
    CHECK(all);
    const char *id = NULL;
    const uint8_t hdcp[] = {0x01, 0x3D, 0x01, 0xAF, 0x96}; /* HDCP enable: not in T1 */
    CHECK(!rs_allowlist_check(0x01, hdcp, 5, &id));
    const uint8_t pktmem[] = {0x01, 0x38, 0x01, 0xC0, 0x00}; /* 0x70 packet memory: left out */
    CHECK(!rs_allowlist_check(0x01, pktmem, 5, &id));
}

static void test_allowlist_t2_unmute(void)
{
    const char *id = NULL;
    const uint8_t t2[] = {0x01, 0x3D, 0x01, 0xD5, 0x00};
    CHECK(rs_allowlist_check(0x01, t2, 5, &id) && strcmp(id, "T2") == 0);
    const uint8_t other[] = {0x01, 0x3D, 0x01, 0xD5, 0x02};
    CHECK(!rs_allowlist_check(0x01, other, 5, &id));
}

static void test_allowlist_t3_input_format(void)
{
    const char *id = NULL;
    const uint8_t a[] = {0x01, 0x3D, 0x01, 0x15, 0x21}, b[] = {0x01, 0x3D, 0x01, 0x16, 0x30},
                  c[] = {0x01, 0x3D, 0x01, 0x48, 0x00};
    CHECK(rs_allowlist_check(0x01, a, 5, &id) && strcmp(id, "T3-a") == 0);
    CHECK(rs_allowlist_check(0x01, b, 5, &id) && strcmp(id, "T3-b") == 0);
    CHECK(rs_allowlist_check(0x01, c, 5, &id) && strcmp(id, "T3-c") == 0);
    const uint8_t no[] = {0x01, 0x3D, 0x01, 0x15, 0x22};
    CHECK(!rs_allowlist_check(0x01, no, 5, &id));
}

static void test_allowlist_t4_csc_latch(void)
{
    const char *id = NULL;
    const uint8_t lo[] = {0x01, 0x3D, 0x01, 0x1F, 0x84};
    CHECK(rs_allowlist_check(0x01, lo, 5, &id));
    const uint8_t no[] = {0x01, 0x3D, 0x01, 0x1F, 0x85};
    CHECK(!rs_allowlist_check(0x01, no, 5, &id));
}

/* ---- TX bring-up / hot-plug supervision (replay) ---- */
static void tx_rd(char *buf, size_t cap, uint8_t reg, uint8_t val)
{
    size_t n = strlen(buf);
    snprintf(buf + n, cap - n,
             "OUT ep=0x01 len=5 data=023d0101%02x status=OK transferred=5\n"
             "IN ep=0x81 cap=1024 status=OK transferred=1 data=%02x\n", reg, val);
}

static void tx_wr(char *buf, size_t cap, uint8_t reg, uint8_t val)
{
    size_t n = strlen(buf);
    snprintf(buf + n, cap - n, "OUT ep=0x01 len=5 data=013d01%02x%02x status=OK transferred=5\n", reg, val);
}

static void tx_bringup_lines(char *buf, size_t cap)
{
    for (size_t i = 0; i < RS_BATCH_T1_COUNT; i++) tx_wr(buf, cap, RS_BATCH_T1[i][0], RS_BATCH_T1[i][1]);
    tx_wr(buf, cap, 0xD5, 0x00);                             /* T2 */
    tx_wr(buf, cap, 0x15, 0x21); tx_wr(buf, cap, 0x16, 0x30); /* T3 */
    tx_wr(buf, cap, 0x48, 0x00);
}

static char tx_buf[64 * 1024];

static void test_tx_poll_reinits_after_hotplug_reset(void)
{
    tx_buf[0] = 0;
    tx_rd(tx_buf, sizeof tx_buf, 0x41, 0x50); tx_rd(tx_buf, sizeof tx_buf, 0x42, 0x50); /* powered down, HPD */
    tx_rd(tx_buf, sizeof tx_buf, 0xF5, 0x75); tx_rd(tx_buf, sizeof tx_buf, 0xF6, 0x11);
    tx_rd(tx_buf, sizeof tx_buf, 0x41, 0x50); tx_rd(tx_buf, sizeof tx_buf, 0x42, 0x50); /* guard re-reads */
    tx_bringup_lines(tx_buf, sizeof tx_buf);
    tx_rd(tx_buf, sizeof tx_buf, 0x96, 0x04); /* sink EDID ready; DVI-only sink: no T5 */
    for (int i = 0; i < 128; i++) {
        size_t n = strlen(tx_buf);
        snprintf(tx_buf + n, sizeof tx_buf - n, "OUT ep=0x01 len=5 data=023f0101%02x status=OK transferred=5\n"
                 "IN ep=0x81 cap=1024 status=OK transferred=1 data=00\n", 0x80 + i);
    }
    rs_transport *t = rs_replay_open_mem(tx_buf);
    CHECK(t != NULL);
    if (!t) return;
    rs_tx_watch w = {0};
    int did = 0;
    CHECK(rs_tx_poll(t, &w, &did) == RS_OK);
    CHECK(did == 1 && w.reinits == 1 && w.failures == 0);
    CHECK(rs_tx_bringup_len() == RS_BATCH_T1_COUNT + 4);
    t->close(t);
}

/* Same packets as the blocking path, spread over calls of at most RS_TX_STEP_READS reads. */
static void test_tx_poll_step_spreads_the_audio_step(void)
{
    tx_buf[0] = 0;
    tx_rd(tx_buf, sizeof tx_buf, 0x41, 0x50); tx_rd(tx_buf, sizeof tx_buf, 0x42, 0x50); /* powered down, HPD */
    tx_rd(tx_buf, sizeof tx_buf, 0xF5, 0x75); tx_rd(tx_buf, sizeof tx_buf, 0xF6, 0x11);
    tx_rd(tx_buf, sizeof tx_buf, 0x41, 0x50); tx_rd(tx_buf, sizeof tx_buf, 0x42, 0x50);
    tx_bringup_lines(tx_buf, sizeof tx_buf);
    tx_rd(tx_buf, sizeof tx_buf, 0x96, 0x00); /* sink EDID not ready yet */
    tx_rd(tx_buf, sizeof tx_buf, 0x96, 0x04); /* ready */
    for (int i = 0; i < 128; i++) {
        size_t n = strlen(tx_buf);
        snprintf(tx_buf + n, sizeof tx_buf - n, "OUT ep=0x01 len=5 data=023f0101%02x status=OK transferred=5\n"
                 "IN ep=0x81 cap=1024 status=OK transferred=1 data=00\n", 0x80 + i);
    }
    rs_transport *t = rs_replay_open_mem(tx_buf);
    CHECK(t != NULL);
    if (!t) return;
    rs_tx_watch w = {0};
    int ev = -1;
    CHECK(rs_tx_poll_step(t, &w, &ev) == RS_OK && ev == 1 && rs_tx_busy(&w)); /* bring-up writes */
    CHECK(rs_tx_poll_step(t, &w, &ev) == RS_OK && ev == 0 && w.phase == 1); /* 0x96: not ready */
    CHECK(rs_tx_poll_step(t, &w, &ev) == RS_OK && ev == 0 && w.phase == 2); /* 0x96: ready */
    int calls = 0;
    while (rs_tx_busy(&w) && calls < 20) {
        unsigned before = w.cea_n;
        CHECK(rs_tx_poll_step(t, &w, &ev) == RS_OK);
        CHECK(w.cea_n - before <= RS_TX_STEP_READS);
        calls++;
    }
    CHECK(calls == 128 / RS_TX_STEP_READS);
    CHECK(ev == 2 && w.hdmi_audio == 0 && w.reinits == 1 && w.failures == 0); /* zero CEA block: DVI, no T5 */
    uint8_t extra[4];
    size_t got = 0;
    CHECK(t->bulk_in(t, 0x81, extra, sizeof extra, &got, 0) == RS_ERR_MISMATCH); /* every recorded packet used, no more */
    t->close(t);
}

static void test_tx_poll_does_nothing_without_hpd_or_when_running(void)
{
    tx_buf[0] = 0;
    tx_rd(tx_buf, sizeof tx_buf, 0x41, 0x50); tx_rd(tx_buf, sizeof tx_buf, 0x42, 0x00); /* no monitor */
    tx_rd(tx_buf, sizeof tx_buf, 0x41, 0x10); tx_rd(tx_buf, sizeof tx_buf, 0x42, 0x70); /* running */
    rs_transport *t = rs_replay_open_mem(tx_buf);
    CHECK(t != NULL);
    if (!t) return;
    rs_tx_watch w = {0};
    int did = 1;
    CHECK(rs_tx_poll(t, &w, &did) == RS_OK && did == 0);
    CHECK(rs_tx_poll(t, &w, &did) == RS_OK && did == 0);
    CHECK(w.polls == 2 && w.reinits == 0);
    t->close(t);
}

static void test_tx_bringup_guard_refuses_wrong_chip(void)
{
    tx_buf[0] = 0;
    tx_rd(tx_buf, sizeof tx_buf, 0xF5, 0x00); tx_rd(tx_buf, sizeof tx_buf, 0xF6, 0x11);
    rs_transport *t = rs_replay_open_mem(tx_buf);
    CHECK(t != NULL);
    if (!t) return;
    size_t failed = 99;
    CHECK(rs_tx_bringup(t, &failed) == RS_ERR_STATE);
    t->close(t);
}

static void test_allowlist_r10_tx_edid_reads(void)
{
    const char *id = NULL;
    int ok = 1;
    for (unsigned r = 0; r < 0x100; r++) {
        const uint8_t pkt[] = {0x02, 0x3F, 0x01, 0x01, (uint8_t)r};
        if (!rs_allowlist_check(0x01, pkt, 5, &id) || strcmp(id, "R10") != 0) ok = 0;
    }
    CHECK(ok);
    const uint8_t wr[] = {0x01, 0x3F, 0x01, 0x00, 0x00}; /* writes to the EDID buffer refused */
    CHECK(!rs_allowlist_check(0x01, wr, 5, &id));
}

static void test_allowlist_t5_hdmi_audio(void)
{
    static const uint8_t t5[6][2] = {{0xAF, 0x06}, {0x0B, 0x8E}, {0x0C, 0xC4}, {0x44, 0x09}, {0x44, 0x49}, {0x44, 0x69}};
    int all = 1;
    for (int i = 0; i < 6; i++) {
        const uint8_t pkt[] = {0x01, 0x3D, 0x01, t5[i][0], t5[i][1]};
        const char *id = NULL;
        all &= rs_allowlist_check(0x01, pkt, 5, &id);
    }
    CHECK(all);
    const char *id = NULL;
    const uint8_t hdcp[] = {0x01, 0x3D, 0x01, 0xAF, 0x86}; /* HDCP enable + HDMI: refused */
    CHECK(!rs_allowlist_check(0x01, hdcp, 5, &id));
}

static void test_allowlist_g4_diagnostic(void)
{
    static const uint8_t g4[][2] = {{0x45, 0x3F}, {0x46, 0x3F}, {0x49, 0x00}, {0x4A, 0x00}, {0x4B, 0x00}, {0x4C, 0x00}};
    static const uint8_t restore[][2] = {{0x45, 0x00}, {0x46, 0x00}, {0x49, 0x3F}, {0x4A, 0x3F}, {0x4B, 0x3F}, {0x4C, 0x3F}};
    int all = 1;
    for (int i = 0; i < 6; i++) {
        const uint8_t a[] = {0x01, 0x4A, 0x01, g4[i][0], g4[i][1]}, b[] = {0x01, 0x4A, 0x01, restore[i][0], restore[i][1]};
        const char *id = NULL;
        all &= rs_allowlist_check(0x01, a, 5, &id) && rs_allowlist_check(0x01, b, 5, &id);
    }
    CHECK(all);
    const char *id = NULL;
    const uint8_t other[] = {0x01, 0x4A, 0x01, 0x51, 0x00}; /* TX unnamed input: not in G4 */
    CHECK(!rs_allowlist_check(0x01, other, 5, &id));
}

static void test_allowlist_r11_chip30_reads(void)
{
    const char *id = NULL;
    int ok = 1;
    for (unsigned r = 0; r < 0x100; r++) {
        const uint8_t pkt[] = {0x02, 0x18, 0x01, 0x01, (uint8_t)r};
        int expect = r <= 0x6D || r == 0x8A;
        int got = rs_allowlist_check(0x01, pkt, 5, &id);
        if (got != expect) ok = 0;
        if (got && r <= 0x6D && r != 0x0D && strcmp(id, "R11") != 0) ok = 0;
    }
    CHECK(ok);
}

static void test_allowlist_c1_codec_init(void)
{
    static const uint8_t c1[][2] = {{0x03, 0x91}, {0x04, 0x10}, {0x05, 0x00}, {0x06, 0x00}, {0x0B, 0x01}, {0x08, 0xC0},
                                    {0x09, 0x30}, {0x0C, 0x00}, {0x15, 0x78}, {0x18, 0x78}, {0x0F, 0x0D}, {0x16, 0x1C},
                                    {0x10, 0x0D}, {0x13, 0x1C}};
    int all = 1;
    for (size_t i = 0; i < sizeof c1 / sizeof c1[0]; i++) {
        const uint8_t pkt[] = {0x01, 0x18, 0x01, c1[i][0], c1[i][1]};
        const char *id = NULL;
        all &= rs_allowlist_check(0x01, pkt, 5, &id) && strncmp(id, "C1", 2) == 0;
    }
    CHECK(all);
    const char *id = NULL;
    const uint8_t lo[] = {0x01, 0x74, 0x01, 0x02, 0x52}, hi[] = {0x01, 0x74, 0x01, 0x02, 0x72};
    CHECK(rs_allowlist_check(0x01, lo, 5, &id));
    CHECK(rs_allowlist_check(0x01, hi, 5, &id));
    const uint8_t dac[] = {0x01, 0x18, 0x01, 0x25, 0xC0}; /* DAC power-up: not in C1 */
    CHECK(!rs_allowlist_check(0x01, dac, 5, &id));
}

static void test_allowlist_m1_hdmi_audio_mux(void)
{
    const char *id = NULL;
    const uint8_t m1[] = {0x01, 0x74, 0x01, 0x02, 0x71};
    CHECK(rs_allowlist_check(0x01, m1, 5, &id) && strcmp(id, "M1") == 0);
    const uint8_t other[] = {0x01, 0x74, 0x01, 0x02, 0x70};
    CHECK(!rs_allowlist_check(0x01, other, 5, &id));
}

static const uint8_t LENOVO_CEA[16] = {0x02, 0x03, 0x1e, 0xf1, 0x4b, 0x01, 0x02, 0x03, 0x04, 0x05, 0x14, 0x11, 0x12, 0x13, 0x10, 0x1f};

static void make_cea(uint8_t cea[128], int hdmi)
{
    memset(cea, 0, 128);
    memcpy(cea, LENOVO_CEA, sizeof LENOVO_CEA); /* tag, rev, dtd offset 0x1e, flags, video block (11 bytes) */
    static const uint8_t rest[] = {0x23, 0x09, 0x07, 0x07, 0x83, 0x01, 0x00, 0x00, 0x65, 0x03, 0x0c, 0x00, 0x10, 0x00};
    memcpy(cea + 16, rest, sizeof rest);
    if (!hdmi) cea[16 + 9] = 0x04; /* break the OUI */
}

static void test_edid_hdmi_vsdb_detection(void)
{
    uint8_t cea[128];
    make_cea(cea, 1);
    CHECK(rs_edid_cea_has_hdmi_vsdb(cea) == 1);
    make_cea(cea, 0);
    CHECK(rs_edid_cea_has_hdmi_vsdb(cea) == 0);
    cea[0] = 0x00; /* not a CEA block */
    CHECK(rs_edid_cea_has_hdmi_vsdb(cea) == 0);
}

static void tx_rd_edid(char *buf, size_t cap, uint8_t reg, uint8_t val)
{
    size_t n = strlen(buf);
    snprintf(buf + n, cap - n,
             "OUT ep=0x01 len=5 data=023f0101%02x status=OK transferred=5\n"
             "IN ep=0x81 cap=1024 status=OK transferred=1 data=%02x\n", reg, val);
}

static void test_tx_enable_hdmi_audio_for_hdmi_sink(void)
{
    uint8_t cea[128];
    make_cea(cea, 1);
    tx_buf[0] = 0;
    tx_rd(tx_buf, sizeof tx_buf, 0x96, 0x24); /* EDID ready */
    for (int i = 0; i < 128; i++) tx_rd_edid(tx_buf, sizeof tx_buf, (uint8_t)(0x80 + i), cea[i]);
    static const uint8_t t5[6][2] = {{0xAF, 0x06}, {0x0B, 0x8E}, {0x0C, 0xC4}, {0x44, 0x09}, {0x44, 0x49}, {0x44, 0x69}};
    for (int i = 0; i < 6; i++) tx_wr(tx_buf, sizeof tx_buf, t5[i][0], t5[i][1]);
    rs_transport *t = rs_replay_open_mem(tx_buf);
    CHECK(t != NULL);
    if (!t) return;
    int en = 0;
    CHECK(rs_tx_enable_hdmi_audio(t, &en) == RS_OK && en == 1);
    t->close(t);
}

static void test_tx_enable_hdmi_audio_skips_dvi_sink(void)
{
    uint8_t cea[128];
    make_cea(cea, 0);
    tx_buf[0] = 0;
    tx_rd(tx_buf, sizeof tx_buf, 0x96, 0x04);
    for (int i = 0; i < 128; i++) tx_rd_edid(tx_buf, sizeof tx_buf, (uint8_t)(0x80 + i), cea[i]);
    rs_transport *t = rs_replay_open_mem(tx_buf); /* no writes recorded: any write is a mismatch */
    CHECK(t != NULL);
    if (!t) return;
    int en = 1;
    CHECK(rs_tx_enable_hdmi_audio(t, &en) == RS_OK && en == 0);
    t->close(t);
}

static void rd_any(char *buf, size_t cap, uint8_t addr8, uint8_t reg, uint8_t val)
{
    size_t n = strlen(buf);
    snprintf(buf + n, cap - n,
             "OUT ep=0x01 len=5 data=02%02x0101%02x status=OK transferred=5\n"
             "IN ep=0x81 cap=1024 status=OK transferred=1 data=%02x\n", addr8 >> 1, reg, val);
}

static void test_bringup_already_up_sends_nothing(void)
{
    static uint8_t edid[256]; /* not used on this path */
    tx_buf[0] = 0;
    rd_any(tx_buf, sizeof tx_buf, 0xE8, 0x02, 0x71); rd_any(tx_buf, sizeof tx_buf, 0xE8, 0x03, 0xCF);
    rd_any(tx_buf, sizeof tx_buf, 0xE8, 0x07, 0x09);
    rd_any(tx_buf, sizeof tx_buf, 0x64, 0x7D, 0x01); rd_any(tx_buf, sizeof tx_buf, 0x40, 0x0C, 0x42);
    rd_any(tx_buf, sizeof tx_buf, 0x20, 0x07, 0x0F); rd_any(tx_buf, sizeof tx_buf, 0x94, 0x47, 0x00);
    rd_any(tx_buf, sizeof tx_buf, 0x30, 0x03, 0x91); rd_any(tx_buf, sizeof tx_buf, 0xE8, 0x02, 0x71);
    rd_any(tx_buf, sizeof tx_buf, 0xE8, 0x02, 0x71);
    rd_any(tx_buf, sizeof tx_buf, 0x7A, 0x41, 0x10); rd_any(tx_buf, sizeof tx_buf, 0x7A, 0x42, 0x70);
    rd_any(tx_buf, sizeof tx_buf, 0x7A, 0xAF, 0x06);
    rs_transport *t = rs_replay_open_mem(tx_buf);
    CHECK(t != NULL);
    if (!t) return;
    rs_bringup_report rep;
    CHECK(rs_bringup(t, edid, NULL, NULL, &rep) == RS_OK);
    CHECK(rep.video_steps == 0 && rep.audio_steps == 0 && rep.tx_up == 0 && rep.tx_hdmi_audio == 0);
    t->close(t);
}

static void test_bringup_refuses_unknown_state(void)
{
    static uint8_t edid[256];
    tx_buf[0] = 0;
    rd_any(tx_buf, sizeof tx_buf, 0xE8, 0x02, 0x55); rd_any(tx_buf, sizeof tx_buf, 0xE8, 0x03, 0xCF);
    rd_any(tx_buf, sizeof tx_buf, 0xE8, 0x07, 0x09);
    rs_transport *t = rs_replay_open_mem(tx_buf);
    CHECK(t != NULL);
    if (!t) return;
    CHECK(rs_bringup(t, edid, NULL, NULL, NULL) == RS_ERR_STATE);
    t->close(t);
}

static void test_edid_verify_rejects_wrong_image(void)
{
    static uint8_t zero[256];
    CHECK(rs_edid_verify(zero, 256) == RS_ERR_MISMATCH);
    CHECK(rs_edid_verify(zero, 128) == RS_ERR_ARG);
}

static void paint_clock(uint8_t *f, unsigned w, unsigned h, uint32_t t, int tear)
{
    for (size_t i = 0; i < (size_t)w * h; i++) { f[2 * i] = 128; f[2 * i + 1] = 16; } /* black */
    double rows[2][2] = {{0.40, 0.50}, {0.55, 0.65}};
    for (int r = 0; r < 2; r++) {
        uint32_t v = (tear && r == 1) ? t + 1 : t;
        for (unsigned i = 0; i < 40; i++) {
            int white = i == 0 || (i >= 2 && i <= 33 && ((v >> (33 - i)) & 1));
            if (!white) continue;
            unsigned x0 = i * w / 40, x1 = (i + 1) * w / 40;
            for (unsigned y = (unsigned)(rows[r][0] * h); y < (unsigned)(rows[r][1] * h); y++)
                for (unsigned x = x0; x < x1; x++) f[(size_t)y * w * 2 + x * 2 + 1] = 235;
        }
    }
}

static void test_latency_decode(void)
{
    static uint8_t f[1920 * 1080 * 2];
    uint32_t code = 0;
    paint_clock(f, 1920, 1080, 0xDEADBEEFu, 0);
    CHECK(rs_latency_decode(f, 1920, 1080, &code) == 1 && code == 0xDEADBEEFu);
    paint_clock(f, 1920, 1080, 0x12345678u, 1); /* rows differ: torn frame */
    CHECK(rs_latency_decode(f, 1920, 1080, &code) == 0);
    memset(f, 16, sizeof f); /* no clock */
    CHECK(rs_latency_decode(f, 1920, 1080, &code) == 0);
}

static void test_mode_fps_and_fpga_codes(void)
{
    CHECK(rs_mode_fps(148, 2200, 1125) == 60);
    CHECK(rs_mode_fps(74, 2200, 1125) == 30);
    CHECK(rs_mode_fps(74, 2750, 1125) == 24);
    CHECK(rs_mode_fps(74, 2640, 1125) == 25);
    CHECK(rs_mode_fps(148, 2640, 1125) == 50);
    CHECK(rs_mode_fps(74, 1650, 750) == 60);
    CHECK(rs_mode_fps(74, 1980, 750) == 50);
    CHECK(rs_mode_fps(27, 858, 525) == 60);
    CHECK(rs_mode_fps(27, 864, 625) == 50);
    CHECK(rs_mode_fps(100, 2200, 1125) == 0); /* 40 fps: not standard */
    CHECK(rs_mode_fps(148, 0, 1125) == 0);
    struct { unsigned w, h, fps; uint8_t res, fr; } ok[] = {
        {1920, 1080, 60, 12, 0}, {1920, 1080, 50, 12, 3}, {1920, 1080, 30, 12, 2}, {1920, 1080, 25, 12, 5},
        {1920, 1080, 24, 12, 6}, {1280, 720, 60, 5, 0}, {1280, 720, 50, 5, 3}, {720, 480, 60, 1, 0},
        {720, 576, 50, 2, 3}, {640, 480, 60, 0, 0}};
    int all = 1;
    for (size_t i = 0; i < sizeof ok / sizeof ok[0]; i++) {
        rs_mode m = {ok[i].w, ok[i].h, 0, 0, 0, 0, ok[i].fps, 0};
        uint8_t res = 99, fr = 99;
        all &= rs_mode_fpga_codes(&m, &res, &fr) == 0 && res == ok[i].res && fr == ok[i].fr;
    }
    CHECK(all);
    uint8_t r, f;
    rs_mode il = {1920, 540, 0, 0, 0, 1, 60, 0};
    CHECK(rs_mode_fpga_codes(&il, &r, &f) == -1);
    rs_mode odd = {1366, 768, 0, 0, 0, 0, 60, 0};
    CHECK(rs_mode_fpga_codes(&odd, &r, &f) == -1);
    rs_mode nofps = {1920, 1080, 0, 0, 0, 0, 0, 0};
    CHECK(rs_mode_fpga_codes(&nofps, &r, &f) == -1);
}

static void test_allowlist_f2_mode_codes(void)
{
    const char *id = NULL;
    static const uint8_t res[] = {0x00, 0x01, 0x02, 0x05, 0x0C}, fr[] = {0x00, 0x02, 0x03, 0x05, 0x06};
    int all = 1;
    for (size_t i = 0; i < 5; i++) {
        const uint8_t a[] = {0x01, 0x10, 0x01, 0x01, res[i]}, b[] = {0x01, 0x10, 0x01, 0x02, fr[i]};
        all &= rs_allowlist_check(0x01, a, 5, &id) && rs_allowlist_check(0x01, b, 5, &id);
    }
    CHECK(all);
    const uint8_t bad1[] = {0x01, 0x10, 0x01, 0x01, 0x03}, bad2[] = {0x01, 0x10, 0x01, 0x02, 0x01};
    CHECK(!rs_allowlist_check(0x01, bad1, 5, &id)); /* 800x600: not offered by the EDID */
    CHECK(!rs_allowlist_check(0x01, bad2, 5, &id)); /* 60i: interlaced not supported */
}

static void test_run_start_mode_batch(void)
{
    static rs_batch b;
    CHECK(rs_build_run_start_mode(&b, 5, 3) == 0);
    CHECK(b.n >= 3 && b.step[1].pkt[3] == 0x01 && b.step[1].pkt[4] == 5 && b.step[2].pkt[3] == 0x02 && b.step[2].pkt[4] == 3);
    CHECK(rs_build_run_start_mode(&b, 3, 0) == -1); /* code not in the F2 set */
    static rs_batch d;
    CHECK(rs_build_run_start(&d) == 0 && d.step[1].pkt[4] == 0x0C && d.step[2].pkt[4] == 0x00);
}

static void test_rx_read_mode_live_registers(void)
{
    tx_buf[0] = 0; /* HDMI map values read live at 1080p60, 2026-11-20 */
    static const uint8_t regs[] = {0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x1E, 0x1F, 0x26, 0x27, 0x06};
    static const uint8_t vals[] = {0x94, 0x57, 0x80, 0x04, 0x38, 0x04, 0x08, 0x98, 0x08, 0xCA, 0x94};
    for (int i = 0; i < 11; i++) rd_any(tx_buf, sizeof tx_buf, 0x68, regs[i], vals[i]);
    rs_transport *t = rs_replay_open_mem(tx_buf);
    CHECK(t != NULL);
    if (!t) return;
    rs_mode m;
    CHECK(rs_rx_read_mode(t, &m) == RS_OK);
    CHECK(m.width == 1920 && m.height == 1080 && !m.interlaced && m.htotal == 2200 && m.vtotal == 1125 && m.fps == 60);
    t->close(t);
}

static void test_hdcp_detection_and_frame(void)
{
    struct { uint8_t io6f, h05; int enc; } cases[] = {{0x10, 0xB0, 0}, {0x11, 0xB0, 1}, {0x10, 0xF0, 1}, {0x11, 0xF0, 1}};
    int all = 1;
    for (int i = 0; i < 4; i++) {
        tx_buf[0] = 0;
        rd_any(tx_buf, sizeof tx_buf, 0x40, 0x6F, cases[i].io6f);
        rd_any(tx_buf, sizeof tx_buf, 0x68, 0x05, cases[i].h05);
        rs_transport *t = rs_replay_open_mem(tx_buf);
        int enc = -1;
        all &= t && rs_rx_read_hdcp(t, &enc) == RS_OK && enc == cases[i].enc;
        if (t) t->close(t);
    }
    CHECK(all);
    static uint8_t f[1280 * 720 * 2];
    rs_make_protected_frame(f, 1280, 720);
    size_t bright = 0;
    for (size_t i = 0; i < 1280u * 720u; i++) if (f[2 * i + 1] > 200) bright++;
    CHECK(bright > 5000 && bright < 1280u * 720u / 4); /* text present, background dark */
    CHECK(f[1] < 24); /* corner is the dark background */
}

static void test_status_screens(void)
{
    static uint8_t f[1920 * 1080 * 2 + 16];
    static const unsigned sizes[][2] = {{1920, 1080}, {1280, 720}, {720, 480}, {640, 480}, {64, 48}};
    for (int k = 0; k < RS_SCREEN_COUNT; k++)
        for (size_t z = 0; z < sizeof sizes / sizeof sizes[0]; z++) {
            unsigned w = sizes[z][0], h = sizes[z][1];
            memset(f, 0xAA, sizeof f);
            rs_make_screen(f, w, h, (rs_screen)k, k == RS_SCREEN_OUT_OF_RANGE ? "Input: 1920x1080i 60 Hz" : NULL);
            size_t bright = 0, untouched = 0;
            for (size_t i = 0; i < (size_t)w * h; i++) {
                if (f[2 * i + 1] > 200) bright++;
                if (f[2 * i] == 0xAA && f[2 * i + 1] == 0xAA) untouched++;
            }
            CHECK(untouched == 0);                 /* every pixel drawn */
            CHECK(f[(size_t)w * h * 2] == 0xAA);    /* nothing written past the frame */
            CHECK(bright > 50 && bright < (size_t)w * h / 4);
            CHECK(f[1] < 40);                       /* top-left corner is background */
        }
    CHECK(strcmp(rs_screen_title(RS_SCREEN_NO_SIGNAL), "NO SIGNAL") == 0);
    rs_make_screen(NULL, 1920, 1080, RS_SCREEN_NO_SIGNAL, NULL); /* no crash */
    rs_make_screen(f, 1921, 100, RS_SCREEN_NO_SIGNAL, NULL);     /* odd width: plain fill, no crash */
}

static void test_p2_pll_gear(void)
{
    const char *id = NULL;
    const uint8_t p2[] = {0x01, 0x34, 0x01, 0x9D, 0x00};
    CHECK(rs_allowlist_check(0x01, p2, 5, &id) && strcmp(id, "P2") == 0);
    tx_buf[0] = 0; /* locked: 1 then 0 */
    size_t n = strlen(tx_buf);
    snprintf(tx_buf + n, sizeof tx_buf - n,
             "OUT ep=0x01 len=5 data=0134019d01 status=OK transferred=5\n"
             "OUT ep=0x01 len=5 data=0134019d00 status=OK transferred=5\n");
    rs_transport *t = rs_replay_open_mem(tx_buf);
    CHECK(t && rs_rx_pll_gear(t, 1) == RS_OK);
    if (t) t->close(t);
    tx_buf[0] = 0; /* not locked: back to the input-select value */
    snprintf(tx_buf, sizeof tx_buf, "OUT ep=0x01 len=5 data=0134019d01 status=OK transferred=5\n");
    t = rs_replay_open_mem(tx_buf);
    CHECK(t && rs_rx_pll_gear(t, 0) == RS_OK);
    if (t) t->close(t);
}

static void test_led_presets_and_allowlist_l2_r12(void)
{
    const char *id = NULL;
    /* every preset step and the init are accepted as FPGA writes */
    for (int p = 0; p < RS_LED_COUNT; p++) {
        size_t n = 0;
        const rs_led_step *st = rs_led_steps((rs_led_preset)p, &n);
        CHECK(st != NULL && n >= 3);
        CHECK(rs_led_from_name(rs_led_name((rs_led_preset)p)) == p);
        for (size_t i = 0; i < n; i++) {
            uint8_t w[5] = {0x01, 0x10, 0x01, st[i].reg, st[i].val};
            CHECK(st[i].reg >= 0x80 && st[i].reg <= 0x89);
            CHECK(rs_allowlist_check(0x01, w, 5, &id) && strcmp(id, "L2") == 0);
        }
    }
    uint8_t i87[5] = {0x01, 0x10, 0x01, 0x87, 0x03}, i89[5] = {0x01, 0x10, 0x01, 0x89, 0x03};
    CHECK(rs_allowlist_check(0x01, i87, 5, &id) && rs_allowlist_check(0x01, i89, 5, &id));
    /* exact driver sequences: no-signal pattern and breathe */
    size_t n = 0;
    const rs_led_step *st = rs_led_steps(RS_LED_C2_SLOW, &n);
    static const uint8_t slow[][2] = {{0x80, 0x22}, {0x81, 0x00}, {0x83, 0x01}, {0x84, 0xF4}, {0x86, 0x21},
                                      {0x80, 0x22}, {0x81, 0x64}, {0x83, 0x03}, {0x84, 0xE8}, {0x86, 0x22}};
    CHECK(n == 10);
    for (size_t i = 0; i < n && i < 10; i++) CHECK(st[i].reg == slow[i][0] && st[i].val == slow[i][1]);
    st = rs_led_steps(RS_LED_C2_BREATHE, &n);
    CHECK(n == 14 && st[2].reg == 0x82 && st[2].val == 0x64 && st[5].reg == 0x85 && st[5].val == 0x02);
    /* values outside the driver's set, other registers, and 0x88 writes are refused */
    uint8_t bad1[5] = {0x01, 0x10, 0x01, 0x81, 0x65};  /* brightness 101 never used */
    uint8_t bad2[5] = {0x01, 0x10, 0x01, 0x88, 0x03};  /* 0x88 never written */
    uint8_t bad3[5] = {0x01, 0x10, 0x01, 0x8A, 0x00};
    uint8_t bad4[5] = {0x01, 0x10, 0x01, 0x87, 0x01};
    CHECK(!rs_allowlist_check(0x01, bad1, 5, &id));
    CHECK(!rs_allowlist_check(0x01, bad2, 5, &id));
    CHECK(!rs_allowlist_check(0x01, bad3, 5, &id));
    CHECK(!rs_allowlist_check(0x01, bad4, 5, &id));
    /* R12 reads 0x80-0x89 only */
    uint8_t r80[5] = {0x02, 0x10, 0x01, 0x01, 0x80}, r89[5] = {0x02, 0x10, 0x01, 0x01, 0x89};
    uint8_t r8a[5] = {0x02, 0x10, 0x01, 0x01, 0x8A}, r7f[5] = {0x02, 0x10, 0x01, 0x01, 0x7F};
    CHECK(rs_allowlist_check(0x01, r80, 5, &id) && strcmp(id, "R12") == 0);
    CHECK(rs_allowlist_check(0x01, r89, 5, &id));
    CHECK(!rs_allowlist_check(0x01, r8a, 5, &id));
    CHECK(!rs_allowlist_check(0x01, r7f, 5, &id));
    CHECK(rs_led_from_name("nope") == -1);
}

static void test_led_scheme_choice(void)
{
    CHECK(rs_led_choose(RS_LEDSTATE_STOPPED, 1080, RS_ACT_RECORDING) == RS_LED_C1);
    CHECK(rs_led_choose(RS_LEDSTATE_WAITING, 0, RS_ACT_STREAMING) == RS_LED_C2_SLOW);
    CHECK(rs_led_choose(RS_LEDSTATE_PROTECTED, 1080, RS_ACT_RECORDING | RS_ACT_STREAMING) == RS_LED_C1_BLINK);
    CHECK(rs_led_choose(RS_LEDSTATE_CAPTURING, 1080, 0) == RS_LED_C2);
    CHECK(rs_led_choose(RS_LEDSTATE_CAPTURING, 720, 0) == RS_LED_BOTH);
    CHECK(rs_led_choose(RS_LEDSTATE_CAPTURING, 480, 0) == RS_LED_BOTH);
    CHECK(rs_led_choose(RS_LEDSTATE_CAPTURING, 720, RS_ACT_RECORDING) == RS_LED_C1_BREATHE);
    CHECK(rs_led_choose(RS_LEDSTATE_CAPTURING, 1080, RS_ACT_STREAMING) == RS_LED_C1_FAST);
    CHECK(rs_led_choose(RS_LEDSTATE_CAPTURING, 1080, RS_ACT_RECORDING | RS_ACT_STREAMING) == RS_LED_ALT);
}

static void test_allowlist_s1_picture_adjust(void)
{
    const char *id = NULL;
    for (int reg = 0x3A; reg <= 0x3C; reg++)
        for (int v = 0; v < 256; v += 51) {
            uint8_t w[5] = {0x01, 0x22, 0x01, (uint8_t)reg, (uint8_t)v};
            CHECK(rs_allowlist_check(0x01, w, 5, &id) && strcmp(id, "S1") == 0);
        }
    uint8_t on[5] = {0x01, 0x22, 0x01, 0x3E, 0x80}, off[5] = {0x01, 0x22, 0x01, 0x3E, 0x00};
    uint8_t bad3e[5] = {0x01, 0x22, 0x01, 0x3E, 0x81}, hue[5] = {0x01, 0x22, 0x01, 0x3D, 0x00};
    uint8_t other[5] = {0x01, 0x22, 0x01, 0x39, 0x00}, wrongmap[5] = {0x01, 0x34, 0x01, 0x3A, 0x80};
    CHECK(rs_allowlist_check(0x01, on, 5, &id) && rs_allowlist_check(0x01, off, 5, &id));
    CHECK(!rs_allowlist_check(0x01, bad3e, 5, &id));
    CHECK(!rs_allowlist_check(0x01, hue, 5, &id));
    CHECK(!rs_allowlist_check(0x01, other, 5, &id));
    CHECK(!rs_allowlist_check(0x01, wrongmap, 5, &id));
    CHECK(rs_rx_cp_adjust(NULL, 0, 128, 128) != RS_OK);
}

static void test_v1_volume(void)
{
    const char *id = NULL;
    static const uint8_t regs[4] = {0x45, 0x46, 0x4D, 0x4E};
    for (int i = 0; i < 4; i++) {
        uint8_t ok[5] = {0x01, 0x4A, 0x01, regs[i], 0x20}, hi[5] = {0x01, 0x4A, 0x01, regs[i], 0x40};
        CHECK(rs_allowlist_check(0x01, ok, 5, &id));
        CHECK(!rs_allowlist_check(0x01, hi, 5, &id));
    }
    static const uint8_t v2[4] = {0x47, 0x48, 0x4F, 0x50}; /* V2: HDMI ("game") input */
    for (int i = 0; i < 4; i++) {
        uint8_t ok[5] = {0x01, 0x4A, 0x01, v2[i], 0x20}, hi[5] = {0x01, 0x4A, 0x01, v2[i], 0x40};
        CHECK(rs_allowlist_check(0x01, ok, 5, &id) && strcmp(id, "V2") == 0);
        CHECK(!rs_allowlist_check(0x01, hi, 5, &id));
    }
    static const uint8_t outside[4] = {0x44, 0x49, 0x4C, 0x51}; /* neighbours stay refused */
    for (int i = 0; i < 4; i++) {
        uint8_t no[5] = {0x01, 0x4A, 0x01, outside[i], 0x20};
        CHECK(!rs_allowlist_check(0x01, no, 5, &id));
    }
    CHECK(rs_mixer_set_aux_volume(NULL, 100, 100) != RS_OK);
    CHECK(rs_volume_code(100) == 0x00 && rs_volume_code(150) == 0x00);
    CHECK(rs_volume_code(0) == 0x3F && rs_volume_code(-5) == 0x3F);
    CHECK(rs_volume_code(50) == 6 && rs_volume_code(25) == 12 && rs_volume_code(10) == 20 && rs_volume_code(1) == 40);
    for (int p = 1; p <= 100; p++) CHECK(rs_volume_code(p) <= 62 && rs_volume_code(p) >= rs_volume_code(p < 100 ? p + 1 : 100));
    CHECK(rs_mixer_set_volume(NULL, 100, 100) != RS_OK);
}

static void test_ntsc_detection(void)
{
    CHECK(rs_mode_is_ntsc(1920, 1080, 60, 3385) == 0);
    CHECK(rs_mode_is_ntsc(1920, 1080, 60, 3387) == 1);
    CHECK(rs_mode_is_ntsc(1920, 1080, 60, 3386) == 1); /* tie: 59.94, as the driver */
    CHECK(rs_mode_is_ntsc(1280, 720, 60, 5081) == 0);
    CHECK(rs_mode_is_ntsc(1280, 720, 60, 5088) == 1);
    CHECK(rs_mode_is_ntsc(1920, 1080, 50, 3385) == -1);  /* only 60 vs 59.94 */
    CHECK(rs_mode_is_ntsc(1920, 1080, 60, 0) == -1);
    CHECK(rs_mode_is_ntsc(1920, 1080, 60, 9000) == -1);  /* far from both */
    CHECK(rs_mode_is_ntsc(1024, 768, 60, 3385) == -1);
    CHECK(rs_rx_read_cp_lines(NULL, NULL) != RS_OK);
}

static void test_x1_aux(void)
{
    /* X1 was withdrawn (2026-11-22): its four packets are refused again */
    const char *id = NULL;
    uint8_t a[5] = {0x01, 0x18, 0x01, 0x11, 0x0F}, b[5] = {0x01, 0x18, 0x01, 0x12, 0xF0};
    uint8_t c[5] = {0x01, 0x18, 0x01, 0x11, 0xFF}, d[5] = {0x01, 0x18, 0x01, 0x12, 0xFF};
    CHECK(!rs_allowlist_check(0x01, a, 5, &id));
    CHECK(!rs_allowlist_check(0x01, b, 5, &id));
    CHECK(!rs_allowlist_check(0x01, c, 5, &id));
    CHECK(!rs_allowlist_check(0x01, d, 5, &id));
}

static void write_file(const char *p, const char *text)
{
    FILE *f = fopen(p, "w");
    if (f) { fputs(text, f); fclose(f); }
}

static int file_text_is(const char *p, const char *text)
{
    char buf[64] = "";
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    return strcmp(buf, text) == 0;
}

static void test_transcript_rotation_and_cleanup(void)
{
    char dir[600];
    CHECK(test_make_dir(dir, sizeof dir, "rs-tr-test") == 0);
    char path[700], part[800];
    snprintf(path, sizeof path, "%s/transcript-x.txt", dir);
    rs_tr_part_name(path, 2, part, sizeof part);
    CHECK(strstr(part, "/transcript-x.2.txt") != NULL);
    write_file(path, "a");
    CHECK(rs_tr_rotate(path, 2) == 0); /* a -> .1 */
    write_file(path, "b");
    CHECK(rs_tr_rotate(path, 2) == 0); /* b -> .1, a -> .2 */
    write_file(path, "c");
    CHECK(rs_tr_rotate(path, 2) == 0); /* c -> .1, b -> .2, a deleted */
    rs_tr_part_name(path, 1, part, sizeof part);
    CHECK(file_text_is(part, "c"));
    rs_tr_part_name(path, 2, part, sizeof part);
    CHECK(file_text_is(part, "b"));
    rs_tr_part_name(path, 3, part, sizeof part);
    CHECK(access(part, F_OK) != 0);
    CHECK(access(path, F_OK) != 0);   /* the caller opens a fresh file */
    CHECK(rs_tr_rotate(path, 2) == -1); /* nothing to rotate */
    /* cleanup: only old "transcript-*.txt" files */
    char other[700];
    snprintf(other, sizeof other, "%s/keep-me.txt", dir);
    write_file(other, "k");
    long long now = (long long)time(NULL);
    CHECK(rs_tr_cleanup(dir, "transcript-", 3600, now) == 0);        /* all fresh */
    CHECK(rs_tr_cleanup(dir, "transcript-", 3600, now + 7200) == 2); /* both parts are now "old" */
    CHECK(access(other, F_OK) == 0);
    CHECK(rs_tr_cleanup("/nonexistent-rs-dir", "transcript-", 1, now) == -1);
    unlink(other);
    rmdir(dir);
}

static void test_sha256(void)
{
    /* FIPS 180-4 / NIST example vectors, plus every padding boundary around one block */
    char h[65];
    rs_sha256_hex((const uint8_t *)"", 0, h);
    CHECK(strcmp(h, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0);
    rs_sha256_hex((const uint8_t *)"abc", 3, h);
    CHECK(strcmp(h, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);
    rs_sha256_hex((const uint8_t *)"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, h);
    CHECK(strcmp(h, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") == 0);
    static uint8_t a[1000];
    memset(a, 'a', sizeof a);
    static const struct { size_t n; const char *h; } V[] = {
        {55, "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318"},
        {56, "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a"},
        {63, "7d3e74a05d7db15bce4ad9ec0658ea98e3f06eeecf16b4c6fff2da457ddc2f34"},
        {64, "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb"},
        {65, "635361c48bb9eab14198e76ea8ab7f1a41685d6ad62aa9146d301d4f17eb0ae0"},
        {119, "31eba51c313a5c08226adf18d4a359cfdfd8d2e816b13f4af952f7ea6584dcfb"},
        {120, "2f3d335432c70b580af0e8e1b3674a7c020d683aa5f73aaaedfdc55af904c21c"},
        {128, "6836cf13bac400e9105071cd6af47084dfacad4e5e302c94bfed24e013afb73e"},
        {256, "02d7160d77e18c6447be80c2e355c7ed4388545271702c50253b0914c65ce5fe"},
        {1000, "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3"},
    };
    for (size_t i = 0; i < sizeof V / sizeof V[0]; i++) {
        rs_sha256_hex(a, V[i].n, h);
        CHECK(strcmp(h, V[i].h) == 0);
    }
}

/* The transcript rotation renames the file while it is still open for writing, on every platform. */
static void test_platform_rename_while_open(void)
{
    char dir[600], a[700], b[700];
    CHECK(test_make_dir(dir, sizeof dir, "rs-plat-test") == 0);
    snprintf(a, sizeof a, "%s/\xd0\xb0.txt", dir); /* a non-ASCII (UTF-8) name */
    snprintf(b, sizeof b, "%s/b.txt", dir);
    FILE *f = rs_plat_fopen(a, "a");
    CHECK(f != NULL);
    if (!f) return;
    fputs("one\n", f);
    fflush(f);
    CHECK(rs_plat_rename(a, b) == 0);
    fputs("two\n", f);
    fclose(f);
    uint64_t size = 0;
    long long mtime = 0;
    CHECK(rs_plat_file_info(a, NULL, NULL) == -1);
    CHECK(rs_plat_file_info(b, &size, &mtime) == 0);
    CHECK(size == 8); /* no line-ending translation */
    CHECK(llabs(mtime - (long long)time(NULL)) < 120);
    f = rs_plat_fopen(b, "a");
    CHECK(f != NULL && ftello(f) == 8); /* appending starts at the file size (rotation limit) */
    if (f) fclose(f);
    CHECK(rs_plat_file_info(dir, NULL, NULL) == -1); /* a folder is not a file */
    CHECK(rs_plat_unlink(b) == 0);
    rmdir(dir);
}

static void test_l3_led_brightness(void)
{
    const char *id = NULL;
    for (unsigned v = 0; v <= 0xFF; v++) {
        uint8_t a[5] = {0x01, 0x10, 0x01, 0x81, (uint8_t)v}, b[5] = {0x01, 0x10, 0x01, 0x82, (uint8_t)v};
        CHECK(rs_allowlist_check(0x01, a, 5, &id) == (v <= 0x64));
        CHECK(rs_allowlist_check(0x01, b, 5, &id) == (v <= 0x64));
    }
    uint8_t mid[5] = {0x01, 0x10, 0x01, 0x81, 0x33};
    CHECK(rs_allowlist_check(0x01, mid, 5, &id) && strcmp(id, "L3") == 0);
    uint8_t other[5] = {0x01, 0x10, 0x01, 0x83, 0x33}; /* step time: not part of L3 */
    CHECK(!rs_allowlist_check(0x01, other, 5, &id));
    uint8_t rd[5] = {0x02, 0x10, 0x01, 0x81, 0x33}; /* wrong opcode */
    CHECK(!rs_allowlist_check(0x01, rd, 5, &id));
    CHECK(rs_led_scale(0x81, 0x64, 50) == 0x32);
    CHECK(rs_led_scale(0x81, 0x46, 100) == 0x46);
    CHECK(rs_led_scale(0x82, 0x46, 30) == 21);
    CHECK(rs_led_scale(0x81, 0x64, 0) == 0);
    CHECK(rs_led_scale(0x81, 0x64, 250) == 0x64); /* clamped */
    CHECK(rs_led_scale(0x80, 0x21, 10) == 0x21);  /* other registers unchanged */
    CHECK(rs_led_scale(0x84, 0xC8, 10) == 0xC8);
    /* every preset at every level is allowed */
    int all_ok = 1;
    for (int p = 0; p < RS_LED_COUNT; p++) {
        size_t n = 0;
        const rs_led_step *st = rs_led_steps((rs_led_preset)p, &n);
        for (unsigned pct = 0; pct <= 100; pct++)
            for (size_t k = 0; k < n; k++) {
                uint8_t w[5] = {0x01, 0x10, 0x01, st[k].reg, rs_led_scale(st[k].reg, st[k].val, pct)};
                if (!rs_allowlist_check(0x01, w, 5, &id)) all_ok = 0;
            }
    }
    CHECK(all_ok);
}

static void test_rate_mismatch(void)
{
    double r = -1;
    CHECK(rs_rate_mismatch(60, 0, 60, 1, &r) == 0 && r == 0);
    CHECK(rs_rate_mismatch(60, 1, 60000, 1001, &r) == 0);           /* 59.94 into 59.94 */
    CHECK(rs_rate_mismatch(60, 0, 30, 1, &r) == 0);                 /* every other frame: even */
    CHECK(rs_rate_mismatch(30, 0, 60, 1, &r) == 0);                 /* each frame twice: even */
    CHECK(rs_rate_mismatch(60, 1, 60, 1, &r) == 1 && r > 16.6 && r < 16.8); /* 59.94 into 60: every 16.7 s */
    CHECK(rs_rate_mismatch(60, 0, 60000, 1001, &r) == 1 && r > 16.6 && r < 16.8);
    CHECK(rs_rate_mismatch(50, 0, 60, 1, &r) == 1 && r > 0.09 && r < 0.11); /* 50 into 60: 10 per second */
    CHECK(rs_rate_mismatch(60, 1, 30, 1, &r) == 1 && r > 16.6 && r < 16.8); /* one skip too many every 16.7 s */
    CHECK(rs_rate_mismatch(0, 0, 60, 1, &r) == -1);
    CHECK(rs_rate_mismatch(60, 0, 60, 0, &r) == -1);
}

static void test_cec_rules(void)
{
    const char *id = NULL;
    uint8_t r00[5] = {0x02, 0x40, 0x01, 0x01, 0x00}, r2f[5] = {0x02, 0x40, 0x01, 0x01, 0x2F};
    uint8_t r30[5] = {0x02, 0x40, 0x01, 0x01, 0x30};
    CHECK(rs_allowlist_check(0x01, r00, 5, &id) && strcmp(id, "R13") == 0);
    CHECK(rs_allowlist_check(0x01, r2f, 5, &id));
    CHECK(!rs_allowlist_check(0x01, r30, 5, &id));
    static const uint8_t ok[4][5] = {{1, 0x40, 1, 0x2A, 0x3F}, {1, 0x40, 1, 0x26, 1}, {1, 0x40, 1, 0x26, 0}, {1, 0x40, 1, 0x2A, 0x3E}};
    for (int i = 0; i < 4; i++) CHECK(rs_allowlist_check(0x01, ok[i], 5, &id) && id[0] == 'C');
    /* never: transmit buffer/length/enable, retries, logical address, soft reset, other values */
    static const uint8_t poll[5][5] = {{1, 0x40, 1, 0x00, 0xF4}, {1, 0x40, 1, 0x00, 0xF8}, {1, 0x40, 1, 0x10, 1}, {1, 0x40, 1, 0x11, 1}, {1, 0x40, 1, 0x11, 0}};
    for (int i = 0; i < 5; i++) CHECK(rs_allowlist_check(0x01, poll[i], 5, &id) && id[0] == 'C');
    static const uint8_t irq[3][5] = {{1, 0x20, 1, 0x50, 0x0F}, {1, 0x20, 1, 0x4E, 0x0F}, {1, 0x20, 1, 0x50, 0x00}};
    for (int i = 0; i < 3; i++) CHECK(rs_allowlist_check(0x01, irq[i], 5, &id) && id[0] == 'I');
    static const uint8_t irq_bad[][5] = {{1, 0x20, 1, 0x50, 0xFF}, {1, 0x20, 1, 0x4F, 0x0F}, {1, 0x20, 1, 0x46, 0x10}, {1, 0x20, 1, 0x4E, 0xFF}};
    for (size_t i = 0; i < sizeof irq_bad / sizeof irq_bad[0]; i++) CHECK(!rs_allowlist_check(0x01, irq_bad[i], 5, &id));
    /* never: any other header, payload bytes, longer frames, retry changes, logical address, soft reset */
    static const uint8_t bad[][5] = {{1, 0x40, 1, 0x00, 0x4F}, {1, 0x40, 1, 0x00, 0x40}, {1, 0x40, 1, 0x01, 0x04}, {1, 0x40, 1, 0x10, 2}, {1, 0x40, 1, 0x12, 0x10},
                                     {1, 0x40, 1, 0x27, 0x10}, {1, 0x40, 1, 0x28, 0x04}, {1, 0x40, 1, 0x2C, 1}, {1, 0x40, 1, 0x2A, 0x01}, {1, 0x40, 1, 0x2A, 0x00},
                                     {1, 0x40, 1, 0x26, 0x02}};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) CHECK(!rs_allowlist_check(0x01, bad[i], 5, &id));
}

int main(void)
{
    test_cec_rules();
    test_rate_mismatch();
    test_l3_led_brightness();
    test_late_reply_is_drained_before_the_next_read();
    test_transcript_rotation_and_cleanup();
    test_sha256();
    test_platform_rename_while_open();
    test_x1_aux();
    test_ntsc_detection();
    test_v1_volume();
    test_allowlist_s1_picture_adjust();
    test_status_screens();
    test_led_scheme_choice();
    test_led_presets_and_allowlist_l2_r12();
    test_batch_g2_table_shape_and_allowlist();
    test_allowlist_g3_volume_zero();
    test_allowlist_r8_codec_bus1_reads();
    test_allowlist_r9_tx_main_map_reads();
    test_batch_t1_table_and_allowlist();
    test_allowlist_t2_unmute();
    test_allowlist_t3_input_format();
    test_allowlist_t4_csc_latch();
    test_tx_poll_reinits_after_hotplug_reset();
    test_tx_poll_step_spreads_the_audio_step();
    test_tx_poll_does_nothing_without_hpd_or_when_running();
    test_tx_bringup_guard_refuses_wrong_chip();
    test_allowlist_r10_tx_edid_reads();
    test_allowlist_t5_hdmi_audio();
    test_allowlist_g4_diagnostic();
    test_allowlist_r11_chip30_reads();
    test_allowlist_c1_codec_init();
    test_allowlist_m1_hdmi_audio_mux();
    test_edid_hdmi_vsdb_detection();
    test_tx_enable_hdmi_audio_for_hdmi_sink();
    test_tx_enable_hdmi_audio_skips_dvi_sink();
    test_bringup_already_up_sends_nothing();
    test_bringup_refuses_unknown_state();
    test_edid_verify_rejects_wrong_image();
    test_latency_decode();
    test_mode_fps_and_fpga_codes();
    test_allowlist_f2_mode_codes();
    test_run_start_mode_batch();
    test_rx_read_mode_live_registers();
    test_hdcp_detection_and_frame();
    test_p2_pll_gear();
    test_allowlist_g1_and_gl730_read_pattern();
    test_allowlist_accepts_audio_format_and_p9();
    test_allowlist_accepts_flush_opcode_14_only_as_single_byte();
    test_run_start_and_stop_follow_driver_restart_order();
    test_allowlist_accepts_p8_and_live_idle();
    test_live_batch_never_writes_reg_08();
    test_allowlist_accepts_batch_v_packets_only();
    test_v1_batch_from_power_on_values();
    test_v2_batch_layout();
    test_run_batch_expect_step_stops_on_mismatch();
    test_allowlist_accepts_approved_vx8897_reads_only();
    test_allowlist_accepts_batch_f_packets_only();
    test_fpga_stream_batch_layout();
    test_fpga_stream_batch_keeps_other_sys_ctl_bits_and_limits_reads();
    test_run_batch_ex_streams_and_always_sends_stop();
    test_allowlist_accepts_driver_observed_fpga_reads_only();
    test_batch_p_plan_reproduces_the_approved_packets();
    test_allowlist_accepts_every_approved_batch_p_packet();
    test_allowlist_refuses_near_misses_of_batch_p();
    test_rmw_registers_lists_distinct_registers_in_order();
    test_plan_rmw_applies_in_sequence_and_skips_noops();
    test_plan_rmw_refuses_missing_initial_value();
    test_allowlist_refuses_edid_ram_writes_without_image();
    test_allowlist_edid_ram_writes_must_match_image();
    test_allowlist_batch_e_fixed_packets();
    test_run_batch_sends_writes_and_polls_until_bit_set();
    test_run_batch_stops_at_first_failure();
    test_run_batch_poll_times_out();
    test_edid_spa_location_finds_hdmi_vendor_block();
    test_edid_spa_location_rejects_edid_without_vendor_block();
    test_edid_batch_layout();
    test_edid_batch_refuses_bad_inputs();
    test_allowlist_read_pattern_accepts_any_adv7604_io_and_hdmi_register();
    test_allowlist_read_pattern_refuses_other_shapes_and_maps();
    test_allowlist_read_pattern_accepts_repeater_and_edid_maps();
    test_allowlist_read_pattern_accepts_cp_and_afe_maps();
    test_allowlist_accepts_w3_w5_reset_pulse_bytes();
    test_reset_pulse_happy_path();
    test_reset_pulse_refuses_unexpected_output_state();
    test_reset_pulse_reports_failed_readback();
    test_i2c_write_encodes_pca9539a_output_write();
    test_i2c_write_refuses_eeprom_and_bad_args();
    test_allowlist_accepts_w1_w2_only();
    test_release_receiver_reset_happy_path();
    test_release_receiver_reset_refuses_unexpected_state();
    test_release_receiver_reset_refuses_when_pins_are_inputs();
    test_release_receiver_reset_reports_failed_readback();
    test_allowlist_accepts_pca9539a_register_reads();
    test_allowlist_refuses_pca9539a_polarity_register_read();
    test_generic_i2c_read8_from_replay();
    test_allowlist_accepts_p2_adv7604_id_read();
    test_adv7604_id_read_from_replay();
    test_recorded_probe_replays();
    test_i2c_read_encodes_fpga_version_read();
    test_i2c_read_bus1_uses_opcode_04();
    test_i2c_read_refuses_eeprom_address_a0();
    test_i2c_read_refuses_odd_address_bad_bus_and_small_buffer();
    test_allowlist_accepts_p1_exactly();
    test_allowlist_refuses_other_register_wrong_endpoint_and_longer_packet();
    test_allowlist_refuses_forbidden_opcodes();
    test_transcript_round_trip();
    test_transcript_comment_and_garbage();
    test_fpga_version_read_from_replay();
    test_fpga_version_read_fails_on_empty_reply();
    test_fpga_version_read_propagates_timeout();
    test_replay_detects_mismatched_packet();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
