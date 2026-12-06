/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Holding registers: FC03 read, FC06 write single, FC16 write multiple,
 * FC23 read/write multiple. Run over every transport.
 */
#include "test_common.h"

h_mode_t g_test_mode;

void setUp(void)
{
    h_setup(g_test_mode, H_DEFAULT_ADDRESS, H_DEFAULT_BAUD);
}

void tearDown(void)
{
    h_teardown();
}

/* ------------------------------- FC03 -------------------------------- */

static void test_fc03_read_single_register(void)
{
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 0x02, BE(0x1000)));
    TEST_ASSERT_EQUAL(1, g_model.calls);
    TEST_ASSERT_EQUAL(M_CALL_HOLDING, g_model.last.kind);
    TEST_ASSERT_EQUAL_UINT16(1, g_model.last.address); /* protocol address + 1 */
    TEST_ASSERT_EQUAL_UINT16(1, g_model.last.count);
    TEST_ASSERT_EQUAL(0, g_model.last.write);
}

static void test_fc03_read_several_registers(void)
{
    EXPECT_RSP(BYTES(0x03, BE(0x0010), BE(3)), BYTES(0x03, 6, BE(0x1010), BE(0x1011), BE(0x1012)));
    TEST_ASSERT_EQUAL_UINT16(0x11, g_model.last.address);
    TEST_ASSERT_EQUAL_UINT16(3, g_model.last.count);
}

static void test_fc03_read_125_registers_is_the_maximum(void)
{
    uint8_t rsp[300];
    int n = xfer(BYTES(0x03, BE(0), BE(125)), rsp);
    TEST_ASSERT_EQUAL_INT(2 + 250, n);
    TEST_ASSERT_EQUAL_HEX8(0x03, rsp[0]);
    TEST_ASSERT_EQUAL_HEX8(250, rsp[1]);
    for (int i = 0; i < 125; i++)
    {
        TEST_ASSERT_EQUAL_HEX16(0x1000 + i, (rsp[2 + 2 * i] << 8) | rsp[3 + 2 * i]);
    }
}

static void test_fc03_read_126_registers_is_rejected(void)
{
    EXPECT_EXCEPTION(BYTES(0x03, BE(0), BE(126)), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc03_read_zero_registers_is_rejected(void)
{
    EXPECT_EXCEPTION(BYTES(0x03, BE(0), BE(0)), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc03_wrong_request_length_is_rejected(void)
{
    EXPECT_EXCEPTION(BYTES(0x03, BE(0), 0x00), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x03, BE(0), BE(1), 0x00), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x03), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc03_unknown_register_gives_illegal_address(void)
{
    /* Model holds callback addresses 1..300 = protocol 0..299. */
    EXPECT_RSP(BYTES(0x03, BE(299), BE(1)), BYTES(0x03, 2, BE(0x1000 + 299)));
    EXPECT_EXCEPTION(BYTES(0x03, BE(299), BE(2)), EX_ILLEGAL_DATA_ADDRESS);
    EXPECT_EXCEPTION(BYTES(0x03, BE(1000), BE(1)), EX_ILLEGAL_DATA_ADDRESS);
}

static void test_fc03_callback_errors_map_to_exceptions(void)
{
    static const struct
    {
        int err;
        uint8_t ex;
    } map[] = {
        {H_ENOREG, EX_ILLEGAL_DATA_ADDRESS},    {H_ETIMEDOUT, EX_SLAVE_BUSY},
        {H_EIO, EX_SLAVE_DEVICE_FAILURE},       {H_EINVAL, EX_SLAVE_DEVICE_FAILURE},
        {H_EPORTERR, EX_SLAVE_DEVICE_FAILURE},  {H_ENORES, EX_SLAVE_DEVICE_FAILURE},
        {H_EILLSTATE, EX_SLAVE_DEVICE_FAILURE},
    };
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
    {
        g_model.fail_kind = M_CALL_HOLDING;
        g_model.fail_code = map[i].err;
        EXPECT_EXCEPTION(BYTES(0x03, BE(0), BE(1)), map[i].ex);
    }
}

static void test_fc03_last_address_does_not_wrap_to_zero(void)
{
    /* Protocol address 0xFFFF is callback address 0x10000, which cannot be
     * represented: 1.x passed address 0 to the callback. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    EXPECT_EXCEPTION(BYTES(0x03, BE(0xFFFF), BE(1)), EX_ILLEGAL_DATA_ADDRESS);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc03_address_plus_count_beyond_64k_is_rejected(void)
{
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    EXPECT_EXCEPTION(BYTES(0x03, BE(0xFFF0), BE(0x20)), EX_ILLEGAL_DATA_ADDRESS);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

/* ------------------------------- FC06 -------------------------------- */

static void test_fc06_write_single_register_echoes_request(void)
{
    EXPECT_RSP(BYTES(0x06, BE(5), BE(0x1234)), BYTES(0x06, BE(5), BE(0x1234)));
    TEST_ASSERT_EQUAL_HEX16(0x1234, g_model.holding[5]);
    TEST_ASSERT_EQUAL_UINT16(6, g_model.last.address);
    TEST_ASSERT_EQUAL_UINT16(1, g_model.last.count);
    TEST_ASSERT_EQUAL(1, g_model.last.write);
}

static void test_fc06_wrong_length_is_rejected(void)
{
    EXPECT_EXCEPTION(BYTES(0x06, BE(5), 0x12), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x06, BE(5), BE(0x1234), 0x00), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL_HEX16(0x1005, g_model.holding[5]);
}

static void test_fc06_unknown_register_gives_illegal_address(void)
{
    EXPECT_EXCEPTION(BYTES(0x06, BE(300), BE(1)), EX_ILLEGAL_DATA_ADDRESS);
}

static void test_fc06_callback_failure(void)
{
    g_model.fail_kind = M_CALL_HOLDING;
    g_model.fail_code = H_EIO;
    EXPECT_EXCEPTION(BYTES(0x06, BE(5), BE(1)), EX_SLAVE_DEVICE_FAILURE);
}

/* ------------------------------- FC16 -------------------------------- */

static void test_fc16_write_multiple_registers(void)
{
    EXPECT_RSP(BYTES(0x10, BE(1), BE(2), 4, BE(0xAABB), BE(0xCCDD)), BYTES(0x10, BE(1), BE(2)));
    TEST_ASSERT_EQUAL_HEX16(0x1000, g_model.holding[0]);
    TEST_ASSERT_EQUAL_HEX16(0xAABB, g_model.holding[1]);
    TEST_ASSERT_EQUAL_HEX16(0xCCDD, g_model.holding[2]);
    TEST_ASSERT_EQUAL_HEX16(0x1003, g_model.holding[3]);
    TEST_ASSERT_EQUAL_UINT16(2, g_model.last.address);
    TEST_ASSERT_EQUAL_UINT16(2, g_model.last.count);
    TEST_ASSERT_EQUAL(1, g_model.last.write);
}

static void write_n_registers(uint16_t n, uint8_t *rsp, int *len)
{
    uint8_t req[260];
    size_t k = 0;
    req[k++] = 0x10;
    req[k++] = 0;
    req[k++] = 0;
    req[k++] = (uint8_t)(n >> 8);
    req[k++] = (uint8_t)n;
    req[k++] = (uint8_t)(2 * n);
    for (uint16_t i = 0; i < n; i++)
    {
        req[k++] = 0xC0;
        req[k++] = (uint8_t)i;
    }
    *len = xfer(req, k, rsp);
}

static void test_fc16_write_120_registers(void)
{
    uint8_t rsp[300];
    int n;
    write_n_registers(120, rsp, &n);
    TEST_ASSERT_EQUAL_INT(5, n);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(((const uint8_t[]){0x10, 0, 0, 0, 120}), rsp, 5);
    TEST_ASSERT_EQUAL_HEX16(0xC077, g_model.holding[119]);
}

static void test_fc16_write_123_registers_is_the_maximum(void)
{
    /* The specification allows 1..123 (0x7B) registers; 1.x only took 120. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    uint8_t rsp[300];
    int n;
    write_n_registers(123, rsp, &n);
    TEST_ASSERT_EQUAL_INT(5, n);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(((const uint8_t[]){0x10, 0, 0, 0, 123}), rsp, 5);
    TEST_ASSERT_EQUAL_HEX16(0xC07A, g_model.holding[122]);
}

static void test_fc16_byte_count_must_match_register_count(void)
{
    EXPECT_EXCEPTION(BYTES(0x10, BE(1), BE(2), 3, BE(0xAABB), BE(0xCCDD)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x10, BE(1), BE(2), 2, BE(0xAABB)), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc16_byte_count_must_match_frame_length(void)
{
    EXPECT_EXCEPTION(BYTES(0x10, BE(1), BE(2), 4, BE(0xAABB)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x10, BE(1), BE(1), 2, BE(0xAABB), 0x00), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc16_zero_registers_is_rejected(void)
{
    EXPECT_EXCEPTION(BYTES(0x10, BE(1), BE(0), 0), EX_ILLEGAL_DATA_VALUE);
}

static void test_fc16_too_short_is_rejected(void)
{
    EXPECT_EXCEPTION(BYTES(0x10, BE(1), BE(1)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x10), EX_ILLEGAL_DATA_VALUE);
}

static void test_fc16_unknown_register_gives_illegal_address(void)
{
    EXPECT_EXCEPTION(BYTES(0x10, BE(299), BE(2), 4, BE(1), BE(2)), EX_ILLEGAL_DATA_ADDRESS);
}

/* ------------------------------- FC23 -------------------------------- */

static void test_fc23_read_write_registers(void)
{
    EXPECT_RSP(BYTES(0x17, BE(0), BE(2), BE(0x10), BE(1), 2, BE(0x5566)),
               BYTES(0x17, 4, BE(0x1000), BE(0x1001)));
    TEST_ASSERT_EQUAL_HEX16(0x5566, g_model.holding[0x10]);
}

static void test_fc23_write_happens_before_read(void)
{
    EXPECT_RSP(BYTES(0x17, BE(3), BE(2), BE(4), BE(2), 4, BE(0xA1A1), BE(0xB2B2)),
               BYTES(0x17, 4, BE(0x1003), BE(0xA1A1)));
    TEST_ASSERT_EQUAL(2, g_model.calls);
    TEST_ASSERT_EQUAL(1, g_model.log[0].write);
    TEST_ASSERT_EQUAL_UINT16(5, g_model.log[0].address);
    TEST_ASSERT_EQUAL(0, g_model.log[1].write);
    TEST_ASSERT_EQUAL_UINT16(4, g_model.log[1].address);
}

static void test_fc23_count_limits(void)
{
    /* read count 1..125, write count 1..121 */
    EXPECT_EXCEPTION(BYTES(0x17, BE(0), BE(0), BE(0), BE(1), 2, BE(1)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x17, BE(0), BE(126), BE(0), BE(1), 2, BE(1)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x17, BE(0), BE(1), BE(0), BE(0), 0), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);

    uint8_t rsp[300];
    int n = xfer(BYTES(0x17, BE(0), BE(125), BE(0), BE(1), 2, BE(7)), rsp);
    TEST_ASSERT_EQUAL_INT(252, n);
}

static void test_fc23_write_count_122_is_rejected(void)
{
    /* A complete request would not fit in a frame: the count check must
     * reject it even though the byte count matches. */
    EXPECT_EXCEPTION(BYTES(0x17, BE(0), BE(1), BE(0), BE(122), 244, BE(1)), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc23_byte_count_must_match_write_count(void)
{
    EXPECT_EXCEPTION(BYTES(0x17, BE(0), BE(1), BE(0), BE(1), 4, BE(1), BE(2)),
                     EX_ILLEGAL_DATA_VALUE);
}

static void test_fc23_write_error_skips_read(void)
{
    EXPECT_EXCEPTION(BYTES(0x17, BE(0), BE(1), BE(299), BE(2), 4, BE(1), BE(2)),
                     EX_ILLEGAL_DATA_ADDRESS);
    TEST_ASSERT_EQUAL(1, g_model.calls);
}

static void test_fc23_read_error(void)
{
    EXPECT_EXCEPTION(BYTES(0x17, BE(299), BE(2), BE(0), BE(1), 2, BE(1)), EX_ILLEGAL_DATA_ADDRESS);
}

static void test_fc23_short_request_is_rejected(void)
{
    /* 1.x returned "success" and echoed the request. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    EXPECT_EXCEPTION(BYTES(0x17, BE(0), BE(1)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x17), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc23_byte_count_must_match_frame_length(void)
{
    /* 1.x wrote stale buffer content past the end of the request. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    EXPECT_EXCEPTION(BYTES(0x17, BE(0), BE(1), BE(0), BE(2), 4, BE(1)), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

int main(void)
{
    UNITY_BEGIN();
    FOR_EACH_MODE({
        RUN_TEST(test_fc03_read_single_register);
        RUN_TEST(test_fc03_read_several_registers);
        RUN_TEST(test_fc03_read_125_registers_is_the_maximum);
        RUN_TEST(test_fc03_read_126_registers_is_rejected);
        RUN_TEST(test_fc03_read_zero_registers_is_rejected);
        RUN_TEST(test_fc03_wrong_request_length_is_rejected);
        RUN_TEST(test_fc03_unknown_register_gives_illegal_address);
        RUN_TEST(test_fc03_callback_errors_map_to_exceptions);
        RUN_TEST(test_fc03_last_address_does_not_wrap_to_zero);
        RUN_TEST(test_fc03_address_plus_count_beyond_64k_is_rejected);
        RUN_TEST(test_fc06_write_single_register_echoes_request);
        RUN_TEST(test_fc06_wrong_length_is_rejected);
        RUN_TEST(test_fc06_unknown_register_gives_illegal_address);
        RUN_TEST(test_fc06_callback_failure);
        RUN_TEST(test_fc16_write_multiple_registers);
        RUN_TEST(test_fc16_write_120_registers);
        RUN_TEST(test_fc16_write_123_registers_is_the_maximum);
        RUN_TEST(test_fc16_byte_count_must_match_register_count);
        RUN_TEST(test_fc16_byte_count_must_match_frame_length);
        RUN_TEST(test_fc16_zero_registers_is_rejected);
        RUN_TEST(test_fc16_too_short_is_rejected);
        RUN_TEST(test_fc16_unknown_register_gives_illegal_address);
        RUN_TEST(test_fc23_read_write_registers);
        RUN_TEST(test_fc23_write_happens_before_read);
        RUN_TEST(test_fc23_count_limits);
        RUN_TEST(test_fc23_write_count_122_is_rejected);
        RUN_TEST(test_fc23_byte_count_must_match_write_count);
        RUN_TEST(test_fc23_write_error_skips_read);
        RUN_TEST(test_fc23_read_error);
        RUN_TEST(test_fc23_short_request_is_rejected);
        RUN_TEST(test_fc23_byte_count_must_match_frame_length);
    });
    return UNITY_END();
}
