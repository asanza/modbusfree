/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Modbus ASCII framing: serial setup, frame delimiters, LRC, character
 * timeout and frame limits.
 */
#include "test_common.h"

void setUp(void)
{
    h_setup(H_ASCII, H_DEFAULT_ADDRESS, H_DEFAULT_BAUD);
}

void tearDown(void)
{
    h_teardown();
}

static const uint8_t read1[] = {0x03, BE(0), BE(1)};

static void rx_str(const char *s)
{
    h_rx_bytes((const uint8_t *)s, strlen(s));
}

static void expect_tx_str(const char *s)
{
    TEST_ASSERT_EQUAL(strlen(s), h_tx_len());
    TEST_ASSERT_EQUAL_CHAR_ARRAY(s, (const char *)h_tx_data(), strlen(s));
}

static void test_serial_line_parameters(void)
{
    TEST_ASSERT_EQUAL_UINT32(19200, h_serial_baud());
    TEST_ASSERT_EQUAL_UINT8(7, h_serial_data_bits());
    TEST_ASSERT_EQUAL_INT(2, h_serial_parity());
    TEST_ASSERT_EQUAL_UINT8(1, h_serial_stop_bits());
    /* 1 second character timeout in 50us ticks */
    TEST_ASSERT_EQUAL_UINT32(20000, h_timer_timeout_50us());
}

static void test_reference_frame(void)
{
    /* LRC = -(0x0A + 0x03 + 0x00 + 0x00 + 0x00 + 0x01) = 0xF2 */
    rx_str(":0A0300000001F2\r\n");
    TEST_ASSERT_EQUAL(H_OK, h_run());
    /* LRC = -(0x0A + 0x03 + 0x02 + 0x10 + 0x00) = 0xE1 */
    expect_tx_str(":0A03021000E1\r\n");
    TEST_ASSERT_TRUE(h_serial_rx_enabled());
    TEST_ASSERT_FALSE(h_serial_tx_enabled());
}

static void test_startup_is_immediate(void)
{
    h_teardown();
    TEST_ASSERT_EQUAL(H_OK, h_init_only(H_ASCII, H_DEFAULT_ADDRESS, H_DEFAULT_BAUD));
    TEST_ASSERT_EQUAL(H_OK, h_enable());
    TEST_ASSERT_TRUE(h_serial_rx_enabled());
    TEST_ASSERT_FALSE(h_timer_enabled());
    TEST_ASSERT_TRUE(h_event_pending()); /* EV_READY */
    TEST_ASSERT_EQUAL(H_OK, h_run());
    EXPECT_RSP(read1, sizeof(read1), BYTES(0x03, 2, BE(0x1000)));
}

static void test_timer_runs_while_frame_is_received(void)
{
    TEST_ASSERT_FALSE(h_timer_enabled());
    rx_str(":0A03");
    TEST_ASSERT_TRUE(h_timer_enabled());
    rx_str("0000");
    TEST_ASSERT_TRUE(h_timer_enabled());
    rx_str("0001F2\r");
    TEST_ASSERT_TRUE(h_timer_enabled());
    rx_str("\n");
    TEST_ASSERT_FALSE(h_timer_enabled());
}

static void test_bad_lrc_is_dropped(void)
{
    rx_str(":0A0300000001F3\r\n");
    TEST_ASSERT_EQUAL(H_EIO, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());
    EXPECT_RSP(read1, sizeof(read1), BYTES(0x03, 2, BE(0x1000)));
}

static void test_frame_shorter_than_3_bytes_is_dropped(void)
{
    rx_str(":0AF6\r\n");
    TEST_ASSERT_EQUAL(H_EIO, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());
}

static void test_colon_restarts_frame(void)
{
    rx_str(":0A0300");
    rx_str(":0A0300000001F2\r\n");
    TEST_ASSERT_EQUAL(H_OK, h_run());
    expect_tx_str(":0A03021000E1\r\n");
}

static void test_colon_after_cr_restarts_frame(void)
{
    rx_str(":0A0300\r");
    rx_str(":0A0300000001F2\r\n");
    TEST_ASSERT_EQUAL(H_OK, h_run());
    expect_tx_str(":0A03021000E1\r\n");
}

static void test_cr_without_lf_discards_frame(void)
{
    rx_str(":0A0300000001F2\rX\n");
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());
    EXPECT_RSP(read1, sizeof(read1), BYTES(0x03, 2, BE(0x1000)));
}

static void test_characters_outside_frame_are_ignored(void)
{
    rx_str("garbage\r\n0A0300000001F2\r\n");
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());
    rx_str("noise:0A0300000001F2\r\n");
    TEST_ASSERT_EQUAL(H_OK, h_run());
    expect_tx_str(":0A03021000E1\r\n");
}

static void test_timeout_discards_partial_frame(void)
{
    rx_str(":0A030000");
    TEST_ASSERT_TRUE(h_timer_fire());
    TEST_ASSERT_FALSE(h_timer_enabled());
    rx_str("0001F2\r\n");
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());
    EXPECT_RSP(read1, sizeof(read1), BYTES(0x03, 2, BE(0x1000)));
}

static void test_timeout_while_waiting_for_lf(void)
{
    rx_str(":0A0300000001F2\r");
    TEST_ASSERT_TRUE(h_timer_fire());
    rx_str("\n");
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());
}

static void test_maximum_frame_is_accepted(void)
{
    /* 253 byte PDU: address + PDU + LRC = 255 bytes */
    uint8_t pdu[253] = {0x41};
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_A));
    EXPECT_RSP(pdu, sizeof(pdu), BYTES(0x41, 0xA1));
}

static void test_oversized_frame_is_dropped(void)
{
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_A));
    rx_str(":0A41");
    for (int i = 0; i < 300; i++)
    {
        rx_str("00");
    }
    rx_str("B5\r\n");
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());
    TEST_ASSERT_EQUAL(0, h_handler_calls());
    EXPECT_RSP(BYTES(0x41), BYTES(0x41, 0xA1));
}

static void test_lower_case_hex_is_accepted(void)
{
    /* The specification uses upper case; accepting lower case is harmless.
     * 1.x decoded lower case letters as garbage. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_A));
    rx_str(":0a41ab0a\r\n"); /* LRC = -(0x0A + 0x41 + 0xAB) = 0x0A */
    TEST_ASSERT_EQUAL(H_OK, h_run());
    expect_tx_str(":0A41A114\r\n");
}

static void test_invalid_hex_character_drops_frame(void)
{
    /* 1.x decoded 'G' as 0xF (in the high nibble), so this frame with a
     * corrupted character was accepted. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    /* write register 0 = 0xF000: ":0A0600 00F000" LRC = -(0x0A+0x06+0xF0) */
    rx_str(":0A060000G00000\r\n");
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());
    TEST_ASSERT_EQUAL(0, g_model.calls);
    rx_str(":0A060000F00000\r\n");
    TEST_ASSERT_EQUAL(H_OK, h_run());
    expect_tx_str(":0A060000F00000\r\n");
}

static void test_response_format(void)
{
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_A));
    rx_str(":0A41B5\r\n");
    TEST_ASSERT_EQUAL(H_OK, h_run());
    /* LRC = -(0x0A + 0x41 + 0xA1) = 0x14 */
    expect_tx_str(":0A41A114\r\n");
}

static void test_timeout_after_aborted_frame(void)
{
    /* CR followed by something other than LF aborts the frame. 1.x left the
     * character timer running and its expiry then failed an assertion. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    rx_str(":0A0300000001F2\rX");
    (void)h_timer_fire();
    TEST_ASSERT_FALSE(h_timer_enabled());
    TEST_ASSERT_EQUAL(H_OK, h_run());
    EXPECT_RSP(read1, sizeof(read1), BYTES(0x03, 2, BE(0x1000)));
}

static void test_close_closes_port(void)
{
    TEST_ASSERT_EQUAL(H_OK, h_disable());
    TEST_ASSERT_EQUAL(H_OK, h_close());
    TEST_ASSERT_EQUAL(1, h_serial_close_calls());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_serial_line_parameters);
    RUN_TEST(test_reference_frame);
    RUN_TEST(test_startup_is_immediate);
    RUN_TEST(test_timer_runs_while_frame_is_received);
    RUN_TEST(test_bad_lrc_is_dropped);
    RUN_TEST(test_frame_shorter_than_3_bytes_is_dropped);
    RUN_TEST(test_colon_restarts_frame);
    RUN_TEST(test_colon_after_cr_restarts_frame);
    RUN_TEST(test_cr_without_lf_discards_frame);
    RUN_TEST(test_characters_outside_frame_are_ignored);
    RUN_TEST(test_timeout_discards_partial_frame);
    RUN_TEST(test_timeout_while_waiting_for_lf);
    RUN_TEST(test_maximum_frame_is_accepted);
    RUN_TEST(test_oversized_frame_is_dropped);
    RUN_TEST(test_lower_case_hex_is_accepted);
    RUN_TEST(test_invalid_hex_character_drops_frame);
    RUN_TEST(test_response_format);
    RUN_TEST(test_timeout_after_aborted_frame);
    RUN_TEST(test_close_closes_port);
    return UNITY_END();
}
