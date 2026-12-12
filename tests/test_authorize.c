/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * The request passed to callbacks, handlers and authorize(), and access
 * control (SR-12): every access is authorized before any data is touched.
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

static void assert_request(const h_request_t *r, uint8_t fc, int table, int write, uint16_t address,
                           uint16_t count)
{
    TEST_ASSERT_EQUAL_HEX8(fc, r->function_code);
    TEST_ASSERT_EQUAL_HEX8(H_DEFAULT_ADDRESS, r->unit);
    TEST_ASSERT_FALSE(r->broadcast);
    TEST_ASSERT_EQUAL_INT(table, r->table);
    TEST_ASSERT_EQUAL_INT(write, r->write);
    TEST_ASSERT_EQUAL_UINT16(address, r->address);
    TEST_ASSERT_EQUAL_UINT16(count, r->count);
}

static void test_callbacks_and_authorize_see_the_access(void)
{
    uint8_t rsp[300];
    TEST_ASSERT_TRUE(xfer(BYTES(0x01, BE(4), BE(10)), rsp) > 0);
    assert_request(h_last_access(), 0x01, H_TABLE_COILS, 0, 5, 10);
    assert_request(h_authorize_log(0), 0x01, H_TABLE_COILS, 0, 5, 10);
    TEST_ASSERT_TRUE(xfer(BYTES(0x02, BE(0), BE(3)), rsp) > 0);
    assert_request(h_last_access(), 0x02, H_TABLE_DISCRETE, 0, 1, 3);
    TEST_ASSERT_TRUE(xfer(BYTES(0x03, BE(9), BE(2)), rsp) > 0);
    assert_request(h_last_access(), 0x03, H_TABLE_HOLDING, 0, 10, 2);
    TEST_ASSERT_TRUE(xfer(BYTES(0x04, BE(1), BE(1)), rsp) > 0);
    assert_request(h_last_access(), 0x04, H_TABLE_INPUT, 0, 2, 1);
    TEST_ASSERT_TRUE(xfer(BYTES(0x05, BE(7), BE(0xFF00)), rsp) > 0);
    assert_request(h_last_access(), 0x05, H_TABLE_COILS, 1, 8, 1);
    TEST_ASSERT_TRUE(xfer(BYTES(0x06, BE(7), BE(1)), rsp) > 0);
    assert_request(h_last_access(), 0x06, H_TABLE_HOLDING, 1, 8, 1);
    TEST_ASSERT_TRUE(xfer(BYTES(0x0F, BE(0), BE(9), 2, 0xFF, 0x01), rsp) > 0);
    assert_request(h_last_access(), 0x0F, H_TABLE_COILS, 1, 1, 9);
    TEST_ASSERT_TRUE(xfer(BYTES(0x10, BE(2), BE(1), 2, BE(5)), rsp) > 0);
    assert_request(h_last_access(), 0x10, H_TABLE_HOLDING, 1, 3, 1);
    TEST_ASSERT_TRUE(xfer(BYTES(0x14, 7, 6, BE(2), BE(30), BE(4)), rsp) > 0);
    assert_request(h_last_access(), 0x14, H_TABLE_FILE, 0, 30, 4);
    TEST_ASSERT_EQUAL_UINT16(2, h_last_access()->file);
    TEST_ASSERT_EQUAL_UINT(9, h_authorize_calls());
}

static void test_denials_map_to_exceptions(void)
{
    h_deny(H_TABLE_HOLDING, 1, H_ENOREG);
    EXPECT_EXCEPTION(BYTES(0x06, BE(0), BE(1)), EX_ILLEGAL_DATA_ADDRESS);
    h_deny(H_TABLE_HOLDING, 1, H_ETIMEDOUT);
    EXPECT_EXCEPTION(BYTES(0x06, BE(0), BE(1)), EX_SLAVE_BUSY);
    h_deny(H_TABLE_HOLDING, 1, H_EIO);
    EXPECT_EXCEPTION(BYTES(0x06, BE(0), BE(1)), EX_SLAVE_DEVICE_FAILURE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
    TEST_ASSERT_EQUAL_HEX16(0x1000, g_model.holding[0]);
    /* reads are still allowed */
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 2, BE(0x1000)));
    h_stats_t s = h_stats();
    TEST_ASSERT_EQUAL_UINT32(3, s.denied);
    TEST_ASSERT_EQUAL_UINT32(3, s.exceptions);
    TEST_ASSERT_EQUAL_UINT32(1, s.busy);
}

static void test_fc23_is_authorized_completely_before_the_write(void)
{
    /* The read part is refused: the write must not have happened. */
    h_deny(H_TABLE_HOLDING, 0, H_ENOREG);
    EXPECT_EXCEPTION(BYTES(0x17, BE(0), BE(1), BE(3), BE(1), 2, BE(0x7777)),
                     EX_ILLEGAL_DATA_ADDRESS);
    TEST_ASSERT_EQUAL(0, g_model.calls);
    TEST_ASSERT_EQUAL_HEX16(0x1003, g_model.holding[3]);
    TEST_ASSERT_EQUAL_UINT(2, h_authorize_calls());
    TEST_ASSERT_EQUAL_INT(1, h_authorize_log(0)->write);
    TEST_ASSERT_EQUAL_INT(0, h_authorize_log(1)->write);
}

static void test_file_writes_are_authorized_completely_first(void)
{
    h_deny(H_TABLE_FILE, -1, H_ENOREG);
    EXPECT_EXCEPTION(
        BYTES(0x15, 18, 6, BE(1), BE(3), BE(1), BE(0x1111), 6, BE(2), BE(7), BE(1), BE(0x2222)),
        EX_ILLEGAL_DATA_ADDRESS);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_broadcast_writes_can_be_refused(void)
{
    if (h_mode() == H_TCP)
    {
        TEST_IGNORE_MESSAGE("serial line only");
    }
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(-1, h_transact(0, BYTES(0x06, BE(4), BE(0x4444)), rsp, 300));
    TEST_ASSERT_EQUAL_HEX16(0x4444, g_model.holding[4]);
    TEST_ASSERT_TRUE(h_authorize_log(0)->broadcast);
    TEST_ASSERT_EQUAL_HEX8(0, h_authorize_log(0)->unit);

    h_deny(-1, 1, H_EIO); /* an application that refuses every write */
    TEST_ASSERT_EQUAL_INT(-1, h_transact(0, BYTES(0x06, BE(4), BE(0x5555)), rsp, 300));
    TEST_ASSERT_EQUAL_HEX16(0x4444, g_model.holding[4]);
}

static void test_broadcast_reads_are_not_executed(void)
{
    if (h_mode() == H_TCP)
    {
        TEST_IGNORE_MESSAGE("serial line only");
    }
    /* Behaviour change: 1.x called the read callbacks for broadcasts. */
    uint8_t rsp[300];
    static const uint8_t reads[][12] = {
        {0x01, 0, 0, 0, 1},
        {0x02, 0, 0, 0, 1},
        {0x03, 0, 0, 0, 1},
        {0x04, 0, 0, 0, 1},
        {0x11},
        {0x14, 7, 6, 0, 1, 0, 0, 0, 1},
        {0x17, 0, 0, 0, 1, 0, 1, 0, 1, 2, 0, 9},
    };
    static const size_t lens[] = {5, 5, 5, 5, 1, 9, 12};
    for (size_t i = 0; i < sizeof(lens) / sizeof(lens[0]); i++)
    {
        TEST_ASSERT_EQUAL_INT(-1, h_transact(0, reads[i], lens[i], rsp, 300));
    }
    TEST_ASSERT_EQUAL(0, g_model.calls);
    TEST_ASSERT_EQUAL_UINT(0, h_authorize_calls());
    TEST_ASSERT_EQUAL_HEX16(0x1001, g_model.holding[1]); /* FC23 wrote nothing */
    TEST_ASSERT_EQUAL_UINT32(7, h_stats().no_responses);
}

static void test_custom_handlers_get_the_request(void)
{
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_A));
    EXPECT_RSP(BYTES(0x41, 1, 2), BYTES(0x41, 0xA1));
    TEST_ASSERT_EQUAL_HEX8(0x41, h_handler_request()->function_code);
    TEST_ASSERT_EQUAL_HEX8(H_DEFAULT_ADDRESS, h_handler_request()->unit);
    TEST_ASSERT_FALSE(h_handler_request()->broadcast);
    TEST_ASSERT_EQUAL_INT(H_TABLE_NONE, h_handler_request()->table);
    TEST_ASSERT_EQUAL_UINT(0, h_authorize_calls()); /* handlers authorize themselves */
}

int main(void)
{
    UNITY_BEGIN();
    FOR_EACH_MODE({
        RUN_TEST(test_callbacks_and_authorize_see_the_access);
        RUN_TEST(test_denials_map_to_exceptions);
        RUN_TEST(test_fc23_is_authorized_completely_before_the_write);
        RUN_TEST(test_file_writes_are_authorized_completely_first);
        RUN_TEST(test_broadcast_writes_can_be_refused);
        RUN_TEST(test_broadcast_reads_are_not_executed);
        RUN_TEST(test_custom_handlers_get_the_request);
    });
    return UNITY_END();
}
