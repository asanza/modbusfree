/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Input registers: FC04. Run over every transport.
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

static void test_fc04_read_single_register(void)
{
    EXPECT_RSP(BYTES(0x04, BE(0), BE(1)), BYTES(0x04, 2, BE(0x2000)));
    TEST_ASSERT_EQUAL(M_CALL_INPUT, g_model.last.kind);
    TEST_ASSERT_EQUAL_UINT16(1, g_model.last.address);
    TEST_ASSERT_EQUAL_UINT16(1, g_model.last.count);
}

static void test_fc04_read_several_registers(void)
{
    EXPECT_RSP(BYTES(0x04, BE(0x20), BE(4)),
               BYTES(0x04, 8, BE(0x2020), BE(0x2021), BE(0x2022), BE(0x2023)));
    TEST_ASSERT_EQUAL_UINT16(0x21, g_model.last.address);
}

static void test_fc04_read_124_registers(void)
{
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(2 + 248, xfer(BYTES(0x04, BE(0), BE(124)), rsp));
    TEST_ASSERT_EQUAL_HEX8(248, rsp[1]);
    TEST_ASSERT_EQUAL_HEX8(0x20, rsp[2 + 2 * 123]);
    TEST_ASSERT_EQUAL_HEX8(123, rsp[3 + 2 * 123]);
}

static void test_fc04_read_125_registers_is_the_maximum(void)
{
    /* The specification allows 1..125 (0x7D); 1.x rejected 125. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(2 + 250, xfer(BYTES(0x04, BE(0), BE(125)), rsp));
    TEST_ASSERT_EQUAL_HEX8(250, rsp[1]);
}

static void test_fc04_count_limits(void)
{
    EXPECT_EXCEPTION(BYTES(0x04, BE(0), BE(0)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x04, BE(0), BE(126)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x04, BE(0), BE(0xFFFF)), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc04_wrong_length_is_rejected(void)
{
    EXPECT_EXCEPTION(BYTES(0x04, BE(0), 1), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x04, BE(0), BE(1), 0), EX_ILLEGAL_DATA_VALUE);
}

static void test_fc04_unknown_register_gives_illegal_address(void)
{
    EXPECT_EXCEPTION(BYTES(0x04, BE(300), BE(1)), EX_ILLEGAL_DATA_ADDRESS);
    EXPECT_EXCEPTION(BYTES(0x04, BE(250), BE(51)), EX_ILLEGAL_DATA_ADDRESS);
}

static void test_fc04_callback_failure(void)
{
    g_model.fail_kind = M_CALL_INPUT;
    g_model.fail_code = H_ETIMEDOUT;
    EXPECT_EXCEPTION(BYTES(0x04, BE(0), BE(1)), EX_SLAVE_BUSY);
}

static void test_fc04_address_wrap_is_rejected(void)
{
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    EXPECT_EXCEPTION(BYTES(0x04, BE(0xFFFF), BE(1)), EX_ILLEGAL_DATA_ADDRESS);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

int main(void)
{
    UNITY_BEGIN();
    FOR_EACH_MODE({
        RUN_TEST(test_fc04_read_single_register);
        RUN_TEST(test_fc04_read_several_registers);
        RUN_TEST(test_fc04_read_124_registers);
        RUN_TEST(test_fc04_read_125_registers_is_the_maximum);
        RUN_TEST(test_fc04_count_limits);
        RUN_TEST(test_fc04_wrong_length_is_rejected);
        RUN_TEST(test_fc04_unknown_register_gives_illegal_address);
        RUN_TEST(test_fc04_callback_failure);
        RUN_TEST(test_fc04_address_wrap_is_rejected);
    });
    return UNITY_END();
}
