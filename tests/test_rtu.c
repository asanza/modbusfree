/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Modbus RTU framing: serial setup, t3.5 timing, CRC, frame limits and the
 * receiver/transmitter state machines.
 */
#include "test_common.h"

void setUp(void)
{
    h_setup(H_RTU, H_DEFAULT_ADDRESS, H_DEFAULT_BAUD);
}

void tearDown(void)
{
    h_teardown();
}

static const uint8_t read1[] = {0x03, BE(0), BE(1)};

static void send_frame(uint8_t address, const uint8_t *pdu, size_t len)
{
    uint8_t frame[300];
    size_t n = rtu_frame(address, pdu, len, frame);
    h_rx_bytes(frame, n);
}

static void restart(uint32_t baud)
{
    h_teardown();
    TEST_ASSERT_EQUAL(H_OK, h_init_only(H_RTU, H_DEFAULT_ADDRESS, baud));
}

static void test_serial_line_parameters(void)
{
    TEST_ASSERT_EQUAL_UINT32(19200, h_serial_baud());
    TEST_ASSERT_EQUAL_UINT8(8, h_serial_data_bits());
    TEST_ASSERT_EQUAL_INT(2, h_serial_parity());
    TEST_ASSERT_EQUAL_UINT8(1, h_serial_stop_bits());
}

static void test_t35_timeout_depends_on_baud_rate(void)
{
    /* t3.5 = 3.5 character times of 11 bits, in 50us ticks; fixed 1750us
     * above 19200 baud. */
    static const struct
    {
        uint32_t baud;
        uint32_t ticks;
    } t[] = {{1200, 641}, {2400, 320}, {4800, 160}, {9600, 80},
             {19200, 40}, {19201, 35}, {38400, 35}, {115200, 35}};
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++)
    {
        restart(t[i].baud);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(t[i].ticks, h_timer_timeout_50us(), "t3.5 ticks");
        TEST_ASSERT_EQUAL_UINT32(t[i].baud, h_serial_baud());
    }
}

static void test_startup_waits_for_t35_of_silence(void)
{
    restart(H_DEFAULT_BAUD);
    TEST_ASSERT_FALSE(h_serial_rx_enabled());
    TEST_ASSERT_EQUAL(H_OK, h_enable());
    TEST_ASSERT_TRUE(h_serial_rx_enabled());
    TEST_ASSERT_FALSE(h_serial_tx_enabled());
    TEST_ASSERT_TRUE(h_timer_enabled());
    TEST_ASSERT_FALSE(h_event_pending());

    TEST_ASSERT_TRUE(h_timer_fire()); /* EV_READY */
    TEST_ASSERT_FALSE(h_timer_enabled());
    TEST_ASSERT_TRUE(h_event_pending());
    TEST_ASSERT_EQUAL(H_OK, h_run());
    EXPECT_RSP(read1, sizeof(read1), BYTES(0x03, 2, BE(0x1000)));
}

static void test_frame_received_during_startup_is_ignored(void)
{
    restart(H_DEFAULT_BAUD);
    TEST_ASSERT_EQUAL(H_OK, h_enable());
    send_frame(H_DEFAULT_ADDRESS, BYTES(0x06, BE(0), BE(0x7777)));
    TEST_ASSERT_TRUE(h_timer_enabled());
    TEST_ASSERT_TRUE(h_timer_fire());
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());
    TEST_ASSERT_EQUAL(0, g_model.calls);
    /* next frame is processed */
    EXPECT_RSP(read1, sizeof(read1), BYTES(0x03, 2, BE(0x1000)));
}

static void test_reference_frame(void)
{
    /* Request from the Modbus over serial line specification examples. */
    restart(H_DEFAULT_BAUD);
    h_teardown();
    h_setup(H_RTU, 0x01, H_DEFAULT_BAUD);
    static const uint8_t req[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x01, 0x84, 0x0A};
    TEST_ASSERT_EQUAL_HEX16(0, ref_crc16(req, sizeof(req)));
    h_rx_bytes(req, sizeof(req));
    TEST_ASSERT_TRUE(h_timer_fire());
    TEST_ASSERT_EQUAL(H_OK, h_run());
    static const uint8_t rsp[] = {0x01, 0x03, 0x02, 0x10, 0x00, 0xB5, 0x84};
    TEST_ASSERT_EQUAL_HEX16(0, ref_crc16(rsp, sizeof(rsp)));
    TEST_ASSERT_EQUAL(sizeof(rsp), h_tx_len());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(rsp, h_tx_data(), sizeof(rsp));
}

static void test_bad_crc_is_dropped(void)
{
    uint8_t frame[300];
    size_t n = rtu_frame(H_DEFAULT_ADDRESS, read1, sizeof(read1), frame);
    frame[n - 1] ^= 0x01;
    h_rx_bytes(frame, n);
    TEST_ASSERT_TRUE(h_timer_fire());
    TEST_ASSERT_EQUAL(H_EIO, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());

    n = rtu_frame(H_DEFAULT_ADDRESS, BYTES(0x06, BE(0), BE(0x7777)), frame);
    frame[3] ^= 0x80;
    h_rx_bytes(frame, n);
    TEST_ASSERT_TRUE(h_timer_fire());
    TEST_ASSERT_EQUAL(H_EIO, h_run());
    TEST_ASSERT_EQUAL(0, g_model.calls);

    EXPECT_RSP(read1, sizeof(read1), BYTES(0x03, 2, BE(0x1000)));
}

static void test_frame_shorter_than_4_bytes_is_dropped(void)
{
    static const uint8_t f3[] = {H_DEFAULT_ADDRESS, 0x00, 0x00};
    uint8_t f[3] = {H_DEFAULT_ADDRESS};
    uint16_t crc = ref_crc16(f, 1);
    f[1] = (uint8_t)crc;
    f[2] = (uint8_t)(crc >> 8);
    h_rx_bytes(f, 3);
    TEST_ASSERT_TRUE(h_timer_fire());
    TEST_ASSERT_EQUAL(H_EIO, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());

    h_rx_bytes(f3, 1);
    TEST_ASSERT_TRUE(h_timer_fire());
    TEST_ASSERT_EQUAL(H_EIO, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());
}

static void test_256_byte_frame_is_accepted(void)
{
    uint8_t pdu[253] = {0x41};
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_A));
    EXPECT_RSP(pdu, sizeof(pdu), BYTES(0x41, 0xA1));
}

static void test_257_byte_frame_is_dropped(void)
{
    uint8_t pdu[254] = {0x41};
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_A));
    send_frame(H_DEFAULT_ADDRESS, pdu, sizeof(pdu));
    TEST_ASSERT_TRUE(h_timer_fire());
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());
    TEST_ASSERT_EQUAL(0, h_handler_calls());
    /* the receiver recovers */
    EXPECT_RSP(BYTES(0x41), BYTES(0x41, 0xA1));
}

static void test_frames_without_gap_merge_and_fail_crc(void)
{
    uint8_t frame[300];
    size_t n = rtu_frame(H_DEFAULT_ADDRESS, read1, sizeof(read1), frame);
    h_rx_bytes(frame, n);
    h_rx_bytes(frame, n);
    TEST_ASSERT_TRUE(h_timer_fire());
    TEST_ASSERT_EQUAL(H_EIO, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());
}

static void test_noise_then_request(void)
{
    static const uint8_t noise[] = {0xFF, 0x00, 0x55, 0xAA, 0x0A, 0x03};
    h_rx_bytes(noise, sizeof(noise));
    TEST_ASSERT_TRUE(h_timer_fire());
    TEST_ASSERT_EQUAL(H_EIO, h_run());
    EXPECT_RSP(read1, sizeof(read1), BYTES(0x03, 2, BE(0x1000)));
}

static void test_transmitter_and_receiver_switching(void)
{
    send_frame(H_DEFAULT_ADDRESS, read1, sizeof(read1));
    TEST_ASSERT_TRUE(h_timer_enabled());
    TEST_ASSERT_TRUE(h_timer_fire());
    TEST_ASSERT_FALSE(h_timer_enabled());
    TEST_ASSERT_TRUE(h_serial_rx_enabled());
    TEST_ASSERT_EQUAL(H_OK, h_poll()); /* received, executed, sending */
    TEST_ASSERT_FALSE(h_serial_rx_enabled());
    TEST_ASSERT_TRUE(h_serial_tx_enabled());
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_TRUE(h_serial_rx_enabled());
    TEST_ASSERT_FALSE(h_serial_tx_enabled());
    TEST_ASSERT_EQUAL(7, h_tx_len());
}

static void test_request_is_dropped_when_master_sends_again(void)
{
    /* Behaviour change: 1.x executed the request and only dropped the
     * response, with part of the new frame already in its buffer. */
    send_frame(H_DEFAULT_ADDRESS, read1, sizeof(read1));
    TEST_ASSERT_TRUE(h_timer_fire());
    static const uint8_t b = 0x0A;
    h_rx_bytes(&b, 1); /* master starts a new frame before we polled */
    TEST_ASSERT_EQUAL(H_OK, h_poll());
    TEST_ASSERT_FALSE(h_serial_tx_enabled());
    TEST_ASSERT_EQUAL(0, h_tx_len());
    TEST_ASSERT_EQUAL(0, g_model.calls);
    TEST_ASSERT_EQUAL_UINT32(1, h_stats().cancelled);
}

static void test_disable_and_enable(void)
{
    TEST_ASSERT_EQUAL(H_OK, h_disable());
    TEST_ASSERT_FALSE(h_serial_rx_enabled());
    TEST_ASSERT_FALSE(h_serial_tx_enabled());
    TEST_ASSERT_FALSE(h_timer_enabled());
    TEST_ASSERT_EQUAL(H_EILLSTATE, h_poll());

    TEST_ASSERT_EQUAL(H_OK, h_enable());
    TEST_ASSERT_TRUE(h_timer_fire());
    TEST_ASSERT_EQUAL(H_OK, h_run());
    EXPECT_RSP(read1, sizeof(read1), BYTES(0x03, 2, BE(0x1000)));
}

static void test_close_closes_port(void)
{
    TEST_ASSERT_EQUAL(H_EILLSTATE, h_close());
    TEST_ASSERT_EQUAL(0, h_serial_close_calls());
    TEST_ASSERT_EQUAL(H_OK, h_disable());
    TEST_ASSERT_EQUAL(H_OK, h_close());
    TEST_ASSERT_EQUAL(1, h_serial_close_calls());
}

static void test_all_valid_slave_addresses(void)
{
    for (int a = 1; a <= 247; a += 13)
    {
        h_teardown();
        h_setup(H_RTU, (uint8_t)a, H_DEFAULT_BAUD);
        uint8_t rsp[300];
        TEST_ASSERT_EQUAL_INT(4, h_transact((uint8_t)a, read1, sizeof(read1), rsp, 300));
        TEST_ASSERT_EQUAL_INT(-1, h_transact((uint8_t)(a + 1), read1, sizeof(read1), rsp, 300));
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_serial_line_parameters);
    RUN_TEST(test_t35_timeout_depends_on_baud_rate);
    RUN_TEST(test_startup_waits_for_t35_of_silence);
    RUN_TEST(test_frame_received_during_startup_is_ignored);
    RUN_TEST(test_reference_frame);
    RUN_TEST(test_bad_crc_is_dropped);
    RUN_TEST(test_frame_shorter_than_4_bytes_is_dropped);
    RUN_TEST(test_256_byte_frame_is_accepted);
    RUN_TEST(test_257_byte_frame_is_dropped);
    RUN_TEST(test_frames_without_gap_merge_and_fail_crc);
    RUN_TEST(test_noise_then_request);
    RUN_TEST(test_transmitter_and_receiver_switching);
    RUN_TEST(test_request_is_dropped_when_master_sends_again);
    RUN_TEST(test_disable_and_enable);
    RUN_TEST(test_close_closes_port);
    RUN_TEST(test_all_valid_slave_addresses);
    return UNITY_END();
}
