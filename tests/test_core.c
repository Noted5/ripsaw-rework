/* Hardware-free tests for the Ripsaw core: encoders, allowlist, transcript
 * format and replay-driven operations. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "allowlist.h"
#include "batch.h"
#include "cmd.h"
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

static void test_allowlist_accepts_p1_exactly(void)
{
    const uint8_t p1[] = {0x02, 0x10, 0x01, 0x01, 0x00};
    const char *id = NULL;
    CHECK(rs_allowlist_check(0x01, p1, sizeof p1, &id));
    CHECK(id && strcmp(id, "P1") == 0);
}

static void test_allowlist_refuses_other_register_wrong_endpoint_and_longer_packet(void)
{
    const uint8_t other_reg[] = {0x02, 0x10, 0x01, 0x01, 0x06};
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
    FILE *f = fmemopen(buf, sizeof buf, "w");
    rs_tr_write(f, &e);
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

int main(void)
{
    test_edid_spa_location_finds_hdmi_vendor_block();
    test_edid_spa_location_rejects_edid_without_vendor_block();
    test_edid_batch_layout();
    test_edid_batch_refuses_bad_inputs();
    test_allowlist_read_pattern_accepts_any_adv7604_io_and_hdmi_register();
    test_allowlist_read_pattern_refuses_other_shapes_and_maps();
    test_allowlist_read_pattern_accepts_repeater_and_edid_maps();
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
