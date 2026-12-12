/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Counters (mb_get_stats) and port contract violations (SR-10): characters
 * delivered while transmitting are dropped and counted, not asserted on.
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

static void test_counters_follow_the_traffic(void)
{
    uint8_t rsp[300];
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 2, BE(0x1000)));
    EXPECT_EXCEPTION(BYTES(0x03, BE(0), BE(0)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x41), EX_ILLEGAL_FUNCTION);
    if (h_mode() != H_TCP)
    {
        TEST_ASSERT_EQUAL_INT(-1, h_transact(0x0B, BYTES(0x03, BE(0), BE(1)), rsp, 300));
        TEST_ASSERT_EQUAL_INT(-1, h_transact(0, BYTES(0x06, BE(0), BE(1)), rsp, 300));
    }
    h_stats_t s = h_stats();
    bool serial = h_mode() != H_TCP;
    TEST_ASSERT_EQUAL_UINT32(serial ? 5 : 3, s.bus_messages);
    TEST_ASSERT_EQUAL_UINT32(serial ? 4 : 3, s.server_messages);
    TEST_ASSERT_EQUAL_UINT32(2, s.exceptions);
    TEST_ASSERT_EQUAL_UINT32(serial ? 1 : 0, s.no_responses);
    TEST_ASSERT_EQUAL_UINT32(0, s.bus_errors);
}

static void test_bad_frames_are_counted(void)
{
    if (h_mode() == H_TCP)
    {
        static const uint8_t bad[] = {0, 1, 0, 9, 0, 6, 1, 3, 0, 0, 0, 1};
        h_tcp_request(bad, sizeof(bad));
        (void)h_run();
    }
    else if (h_mode() == H_RTU)
    {
        static const uint8_t bad[] = {H_DEFAULT_ADDRESS, 3, 0, 0, 0, 1, 0, 0};
        h_rx_bytes(bad, sizeof(bad));
        (void)h_timer_fire();
        (void)h_run();
        uint8_t big[300];
        memset(big, 0x55, sizeof(big));
        h_rx_bytes(big, sizeof(big));
        (void)h_timer_fire();
        (void)h_run();
        TEST_ASSERT_EQUAL_UINT32(1, h_stats().overruns);
    }
    else
    {
        static const char bad[] = ":0A0300000001FF\r\n:0A03G\r\n";
        h_rx_bytes((const uint8_t *)bad, sizeof(bad) - 1);
        (void)h_run();
    }
    TEST_ASSERT_TRUE(h_stats().bus_errors >= 1);
    TEST_ASSERT_EQUAL_UINT32(0, h_stats().server_messages);
}

static void test_characters_while_transmitting_are_dropped_and_counted(void)
{
    if (h_mode() == H_TCP)
    {
        TEST_IGNORE_MESSAGE("serial line only");
    }
    uint8_t f[64];
    size_t n = h_mode() == H_RTU ? rtu_frame(H_DEFAULT_ADDRESS, BYTES(0x03, BE(0), BE(9)), f)
                                 : ascii_frame(H_DEFAULT_ADDRESS, BYTES(0x03, BE(0), BE(9)), f);
    h_tx_clear();
    h_rx_bytes(f, n);
    (void)h_timer_fire(); /* RTU t3.5; nothing in ASCII */
    TEST_ASSERT_EQUAL(H_OK, h_poll());
    TEST_ASSERT_TRUE(h_serial_tx_enabled());
    /* The echo of our own response, as a transceiver with its receiver on
     * would deliver it. 1.x hit an assert here. */
    h_rx_bytes_while_disabled(f, n);
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_TRUE(h_stats().port_errors >= 1);
    TEST_ASSERT_TRUE(h_tx_len() > 0);
    /* nothing was received from it */
    TEST_ASSERT_EQUAL_UINT32(1, h_stats().server_messages);
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 2, BE(0x1000)));
}

static void test_clear(void)
{
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 2, BE(0x1000)));
    TEST_ASSERT_TRUE(h_stats().bus_messages > 0);
    h_clear_stats();
    h_stats_t s = h_stats();
    TEST_ASSERT_EQUAL_UINT32(0, s.bus_messages);
    TEST_ASSERT_EQUAL_UINT32(0, s.server_messages);
}

int main(void)
{
    UNITY_BEGIN();
    FOR_EACH_MODE({
        RUN_TEST(test_counters_follow_the_traffic);
        RUN_TEST(test_bad_frames_are_counted);
        RUN_TEST(test_characters_while_transmitting_are_dropped_and_counted);
        RUN_TEST(test_clear);
    });
    return UNITY_END();
}
