/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Request dispatching: function handler table, exceptions, addressing and
 * broadcasts. Run over every transport.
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

/* ------------------------- handler table ------------------------- */

static void test_unknown_function_gives_illegal_function(void)
{
    EXPECT_EXCEPTION(BYTES(0x41), EX_ILLEGAL_FUNCTION);
    EXPECT_EXCEPTION(BYTES(0x41, 1, 2, 3), EX_ILLEGAL_FUNCTION);
    EXPECT_EXCEPTION(BYTES(0x7F), EX_ILLEGAL_FUNCTION);
    EXPECT_EXCEPTION(BYTES(0x08, 0, 0, 0x12, 0x34), EX_ILLEGAL_FUNCTION); /* diagnostics */
    EXPECT_EXCEPTION(BYTES(0x2B, 0x0E, 1, 0), EX_ILLEGAL_FUNCTION);       /* device id */
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_function_code_zero_gives_illegal_function(void)
{
    EXPECT_RSP(BYTES(0x00), BYTES(0x80, EX_ILLEGAL_FUNCTION));
}

static void test_custom_handler(void)
{
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_A));
    EXPECT_RSP(BYTES(0x41, 1, 2, 3), BYTES(0x41, 0xA1));
    TEST_ASSERT_EQUAL(1, h_handler_calls());
}

static void test_custom_handler_exception(void)
{
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x64, H_HANDLER_EXCEPTION));
    EXPECT_EXCEPTION(BYTES(0x64), EX_SLAVE_DEVICE_FAILURE);
    TEST_ASSERT_EQUAL(1, h_handler_calls());
}

static void test_remove_builtin_handler(void)
{
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x03, H_HANDLER_NONE));
    EXPECT_EXCEPTION(BYTES(0x03, BE(0), BE(1)), EX_ILLEGAL_FUNCTION);
    TEST_ASSERT_EQUAL(0, g_model.calls);

    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x03, H_HANDLER_DEFAULT));
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 2, BE(0x1000)));
}

static void test_handlers_after_a_removed_one_stay_reachable(void)
{
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x11, H_HANDLER_NONE));
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x04, H_HANDLER_NONE));
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 2, BE(0x1000)));
    EXPECT_RSP(BYTES(0x02, BE(0), BE(1)), BYTES(0x02, 1, 0x01));
    EXPECT_EXCEPTION(BYTES(0x04, BE(0), BE(1)), EX_ILLEGAL_FUNCTION);
}

static void test_removing_unknown_handler_is_ok(void)
{
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x55, H_HANDLER_NONE));
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 2, BE(0x1000)));
}

static void test_invalid_function_codes_are_refused(void)
{
    TEST_ASSERT_EQUAL(H_EINVAL, h_register_handler(0, H_HANDLER_A));
    TEST_ASSERT_EQUAL(H_EINVAL, h_register_handler(128, H_HANDLER_A));
    TEST_ASSERT_EQUAL(H_EINVAL, h_register_handler(0xFF, H_HANDLER_A));
    TEST_ASSERT_EQUAL(H_EINVAL, h_register_handler(0, H_HANDLER_NONE));
}

static void test_registering_replaces_existing_handler(void)
{
    /* 1.x added a second entry for the function code; the first one kept
     * answering. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_A));
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_B));
    EXPECT_RSP(BYTES(0x41), BYTES(0x41, 0xB2));
}

static void test_builtin_handler_can_be_overridden(void)
{
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x03, H_HANDLER_A));
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 0xA1));
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_one_handler_for_several_function_codes(void)
{
    /* 1.x matched entries by handler pointer: registering the same handler
     * for a second code silently unregistered the first. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_A));
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x42, H_HANDLER_A));
    EXPECT_RSP(BYTES(0x41), BYTES(0x41, 0xA1));
    EXPECT_RSP(BYTES(0x42), BYTES(0x42, 0xA1));
}

static void test_exception_response_for_high_function_code(void)
{
    /* Requests with the error bit set are not valid function codes. */
    EXPECT_RSP(BYTES(0x83, 0, 0), BYTES(0x83, EX_ILLEGAL_FUNCTION));
}

/* --------------------------- addressing --------------------------- */

static void test_request_for_other_slave_is_ignored(void)
{
    SERIAL_ONLY();
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(-1, h_transact(0x0B, BYTES(0x06, BE(1), BE(0x5555)), rsp, 300));
    TEST_ASSERT_EQUAL_INT(-1, h_transact(0xF7, BYTES(0x06, BE(1), BE(0x5555)), rsp, 300));
    TEST_ASSERT_EQUAL(0, g_model.calls);
    TEST_ASSERT_EQUAL_HEX16(0x1001, g_model.holding[1]);
    /* and the stack still answers its own address */
    EXPECT_RSP(BYTES(0x03, BE(1), BE(1)), BYTES(0x03, 2, BE(0x1001)));
}

static void test_broadcast_write_is_executed_without_response(void)
{
    SERIAL_ONLY();
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(-1, h_transact(0x00, BYTES(0x06, BE(1), BE(0x5555)), rsp, 300));
    TEST_ASSERT_EQUAL_HEX16(0x5555, g_model.holding[1]);
    TEST_ASSERT_EQUAL_INT(-1, h_transact(0x00, BYTES(0x0F, BE(0), BE(3), 1, 0x07), rsp, 300));
    TEST_ASSERT_TRUE(g_model.coils[1]);
}

static void test_broadcast_errors_are_not_answered(void)
{
    SERIAL_ONLY();
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(-1, h_transact(0x00, BYTES(0x41), rsp, 300));
    TEST_ASSERT_EQUAL_INT(-1, h_transact(0x00, BYTES(0x03, BE(0), BE(0)), rsp, 300));
    TEST_ASSERT_EQUAL_INT(-1, h_transact(0x00, BYTES(0x03, BE(0), BE(1)), rsp, 300));
    EXPECT_RSP(BYTES(0x03, BE(1), BE(1)), BYTES(0x03, 2, BE(0x1001)));
}

static void test_tcp_answers_any_unit_id(void)
{
    if (h_mode() != H_TCP)
    {
        TEST_IGNORE_MESSAGE("TCP only");
    }
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(4, h_transact(0x00, BYTES(0x03, BE(0), BE(1)), rsp, 300));
    TEST_ASSERT_EQUAL_INT(4, h_transact(0x01, BYTES(0x03, BE(0), BE(1)), rsp, 300));
    TEST_ASSERT_EQUAL_INT(4, h_transact(0xFF, BYTES(0x03, BE(0), BE(1)), rsp, 300));
}

static void test_many_requests_in_sequence(void)
{
    for (int i = 0; i < 50; i++)
    {
        EXPECT_RSP(BYTES(0x06, BE(i), BE(0x4000 + i)), BYTES(0x06, BE(i), BE(0x4000 + i)));
        EXPECT_RSP(BYTES(0x03, BE(i), BE(1)), BYTES(0x03, 2, BE(0x4000 + i)));
    }
}

int main(void)
{
    UNITY_BEGIN();
    FOR_EACH_MODE({
        RUN_TEST(test_unknown_function_gives_illegal_function);
        RUN_TEST(test_function_code_zero_gives_illegal_function);
        RUN_TEST(test_custom_handler);
        RUN_TEST(test_custom_handler_exception);
        RUN_TEST(test_remove_builtin_handler);
        RUN_TEST(test_handlers_after_a_removed_one_stay_reachable);
        RUN_TEST(test_removing_unknown_handler_is_ok);
        RUN_TEST(test_invalid_function_codes_are_refused);
        RUN_TEST(test_registering_replaces_existing_handler);
        RUN_TEST(test_builtin_handler_can_be_overridden);
        RUN_TEST(test_one_handler_for_several_function_codes);
        RUN_TEST(test_exception_response_for_high_function_code);
        RUN_TEST(test_request_for_other_slave_is_ignored);
        RUN_TEST(test_broadcast_write_is_executed_without_response);
        RUN_TEST(test_broadcast_errors_are_not_answered);
        RUN_TEST(test_tcp_answers_any_unit_id);
        RUN_TEST(test_many_requests_in_sequence);
    });
    return UNITY_END();
}
