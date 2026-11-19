/* Hardware-free tests for the Ripsaw core: encoders, allowlist, transcript
 * format and replay-driven operations. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "allowlist.h"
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

int main(void)
{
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
