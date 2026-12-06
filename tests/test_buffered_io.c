/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Buffered serial I/O: serial_send with mb_port_on_tx_done, and received
 * data delivered in blocks (mb_port_on_rx_bytes) or as whole frames
 * (mb_port_on_rx_frame). The behavioural suite also runs in this mode (the
 * "bufio" flavour); these tests cover what is specific to it.
 */
#include "fake_port.h"
#include "frames.h"
#include "model.h"
#include "unity.h"

#include "modbusfree.h"

#include <string.h>

static mb_t mb;
static fake_port_t port;
static model_t model;
static mb_port_ops_t ops;

static mb_err_t cb_holding(void *user, uint8_t *buf, uint16_t address, uint16_t count,
                           mb_reg_mode_t mode)
{
    return (mb_err_t)model_holding(user, buf, address, count, mode == MB_REG_WRITE);
}

static const mb_callbacks_t callbacks = {.holding = cb_holding};

void setUp(void)
{
    model_reset(&model);
    fake_reset(&port, &mb, false);
    port.buffered = true;
    ops = fake_ops_buffered;
    memset(&mb, 0, sizeof(mb));
}

void tearDown(void)
{
    (void)mb_disable(&mb);
    (void)mb_close(&mb);
}

static void start(mb_mode_t mode)
{
    mb_config_t cfg = {
        .mode = mode,
        .port = &ops,
        .port_ctx = &port,
        .callbacks = &callbacks,
        .user = &model,
        .slave_address = 1,
        .baud_rate = 19200,
    };
    TEST_ASSERT_EQUAL(MB_OK, mb_init(&mb, &cfg));
    TEST_ASSERT_EQUAL(MB_OK, mb_enable(&mb));
    if (mode == MB_MODE_RTU)
    {
        TEST_ASSERT_TRUE(fake_timer_fire(&port));
    }
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
}

/* Read `count` holding registers starting at 0. */
static size_t read_request(mb_mode_t mode, uint16_t count, uint8_t *frame)
{
    const uint8_t pdu[] = {0x03, 0, 0, (uint8_t)(count >> 8), (uint8_t)count};
    return mode == MB_MODE_RTU ? rtu_frame(1, pdu, sizeof(pdu), frame)
                               : ascii_frame(1, pdu, sizeof(pdu), frame);
}

static void assert_read_response(mb_mode_t mode, uint16_t count)
{
    uint8_t raw[300];
    const uint8_t *rsp = port.tx;
    size_t len = port.txlen;
    if (mode == MB_MODE_ASCII)
    {
        int n = ascii_decode(port.tx, port.txlen, raw);
        TEST_ASSERT_TRUE(n > 0);
        rsp = raw;
        len = (size_t)n;
        TEST_ASSERT_EQUAL_size_t(3 + 2u * count + 1, len);
    }
    else
    {
        TEST_ASSERT_EQUAL_size_t(3 + 2u * count + 2, len);
        TEST_ASSERT_EQUAL_HEX16(0, ref_crc16(rsp, len));
    }
    TEST_ASSERT_EQUAL_HEX8(0x01, rsp[0]);
    TEST_ASSERT_EQUAL_HEX8(0x03, rsp[1]);
    TEST_ASSERT_EQUAL_UINT8(2 * count, rsp[2]);
    for (uint16_t i = 0; i < count; i++)
    {
        TEST_ASSERT_EQUAL_HEX16(0x1000 + i, (rsp[3 + 2 * i] << 8) | rsp[4 + 2 * i]);
    }
}

/* ------------------------------- transmit ------------------------------- */

static void test_rtu_response_is_sent_in_one_block(void)
{
    start(MB_MODE_RTU);
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_RTU, 125, frame);
    fake_rx(&port, frame, n);
    TEST_ASSERT_TRUE(fake_timer_fire(&port));
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
    TEST_ASSERT_EQUAL_UINT(1, port.send_calls);
    TEST_ASSERT_EQUAL_UINT16(255, port.max_send_len);
    assert_read_response(MB_MODE_RTU, 125);
}

static void test_ascii_response_is_sent_in_chunks(void)
{
    start(MB_MODE_ASCII);
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_ASCII, 125, frame);
    fake_rx(&port, frame, n);
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
    /* 1 + 2 * 254 + 2 characters */
    TEST_ASSERT_EQUAL_size_t(511, port.txlen);
    TEST_ASSERT_EQUAL_UINT((511 + MB_SER_TX_CHUNK - 1) / MB_SER_TX_CHUNK, port.send_calls);
    TEST_ASSERT_EQUAL_UINT16(MB_SER_TX_CHUNK, port.max_send_len);
    assert_read_response(MB_MODE_ASCII, 125);
}

static void test_receiver_returns_only_after_the_last_block(void)
{
    start(MB_MODE_ASCII);
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_ASCII, 20, frame);
    fake_rx(&port, frame, n);
    (void)mb_poll(&mb); /* frame received */
    (void)mb_poll(&mb); /* execute: first block handed over */
    TEST_ASSERT_TRUE(port.tx_busy);
    unsigned blocks = 1;
    while (port.tx_busy)
    {
        TEST_ASSERT_TRUE(port.tx_en);
        TEST_ASSERT_FALSE(port.rx_en);
        TEST_ASSERT_FALSE(mb_event_pending(&mb));
        port.tx_busy = false;
        (void)mb_port_on_tx_done(&mb);
        blocks += port.tx_busy ? 1 : 0;
    }
    /* last tx_done: frame sent, back to receiving */
    TEST_ASSERT_EQUAL_UINT(port.send_calls, blocks);
    TEST_ASSERT_TRUE(mb_event_pending(&mb));
    TEST_ASSERT_TRUE(port.rx_en);
    TEST_ASSERT_FALSE(port.tx_en);
    assert_read_response(MB_MODE_ASCII, 20);
}

static void test_rtu_back_to_receiving_after_tx_done(void)
{
    start(MB_MODE_RTU);
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_RTU, 1, frame);
    fake_rx(&port, frame, n);
    TEST_ASSERT_TRUE(fake_timer_fire(&port));
    (void)mb_poll(&mb);
    (void)mb_poll(&mb);
    TEST_ASSERT_TRUE(port.tx_busy);
    TEST_ASSERT_FALSE(port.rx_en);
    TEST_ASSERT_FALSE(mb_event_pending(&mb));
    port.tx_busy = false;
    TEST_ASSERT_TRUE(mb_port_on_tx_done(&mb));
    TEST_ASSERT_TRUE(port.rx_en);
    TEST_ASSERT_FALSE(port.tx_en);
    TEST_ASSERT_EQUAL(MB_OK, mb_poll(&mb)); /* frame sent */
}

static void test_tx_empty_is_ignored_in_buffered_mode(void)
{
    start(MB_MODE_RTU);
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_RTU, 1, frame);
    fake_rx(&port, frame, n);
    TEST_ASSERT_TRUE(fake_timer_fire(&port));
    (void)mb_poll(&mb);
    (void)mb_poll(&mb);
    size_t sent = port.txlen;
    TEST_ASSERT_FALSE(mb_port_on_tx_empty(&mb));
    TEST_ASSERT_FALSE(mb_port_on_tx_empty(&mb));
    TEST_ASSERT_EQUAL_size_t(sent, port.txlen);
    TEST_ASSERT_TRUE(port.tx_en);
}

static void test_spurious_tx_done_is_ignored(void)
{
    start(MB_MODE_RTU);
    TEST_ASSERT_FALSE(mb_port_on_tx_done(&mb));
    TEST_ASSERT_TRUE(port.rx_en);
    tearDown();
    setUp();
    start(MB_MODE_ASCII);
    TEST_ASSERT_FALSE(mb_port_on_tx_done(&mb));
    TEST_ASSERT_FALSE(mb_event_pending(&mb));
}

static void test_tx_done_is_ignored_in_byte_mode(void)
{
    port.buffered = false;
    ops = fake_ops;
    start(MB_MODE_RTU);
    TEST_ASSERT_FALSE(mb_port_on_tx_done(&mb));
}

static void test_send_failure_drops_the_response(void)
{
    for (int mode = MB_MODE_RTU; mode <= MB_MODE_ASCII; mode++)
    {
        start((mb_mode_t)mode);
        uint8_t frame[64];
        size_t n = read_request((mb_mode_t)mode, 1, frame);

        port.fail_send = true;
        fake_rx(&port, frame, n);
        if (mode == MB_MODE_RTU)
        {
            TEST_ASSERT_TRUE(fake_timer_fire(&port));
        }
        TEST_ASSERT_EQUAL(MB_EIO, fake_run(&port));
        TEST_ASSERT_EQUAL_size_t(0, port.txlen);
        TEST_ASSERT_TRUE(port.rx_en);
        TEST_ASSERT_FALSE(port.tx_en);

        /* the next request is answered */
        port.fail_send = false;
        fake_rx(&port, frame, n);
        if (mode == MB_MODE_RTU)
        {
            TEST_ASSERT_TRUE(fake_timer_fire(&port));
        }
        TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
        assert_read_response((mb_mode_t)mode, 1);
        tearDown();
        setUp();
    }
}

static void test_ascii_send_failure_in_a_later_block(void)
{
    start(MB_MODE_ASCII);
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_ASCII, 50, frame);
    fake_rx(&port, frame, n);
    (void)mb_poll(&mb);
    (void)mb_poll(&mb);
    TEST_ASSERT_TRUE(port.tx_busy);
    port.tx_busy = false;
    port.fail_send = true;
    TEST_ASSERT_FALSE(mb_port_on_tx_done(&mb));
    /* rest of the frame dropped, receiving again */
    TEST_ASSERT_TRUE(port.rx_en);
    TEST_ASSERT_FALSE(port.tx_en);
    TEST_ASSERT_FALSE(mb_port_on_tx_done(&mb));

    port.fail_send = false;
    port.txlen = 0;
    fake_rx(&port, frame, n);
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
    assert_read_response(MB_MODE_ASCII, 50);
}

/* -------------------------------- receive ------------------------------- */

static void test_rx_bytes_in_any_block_size(void)
{
    for (int mode = MB_MODE_RTU; mode <= MB_MODE_ASCII; mode++)
    {
        uint8_t frame[64];
        size_t n = read_request((mb_mode_t)mode, 3, frame);
        for (size_t chunk = 0; chunk <= n; chunk++)
        {
            start((mb_mode_t)mode);
            port.rx_chunk = chunk;
            fake_rx(&port, frame, n);
            if (mode == MB_MODE_RTU)
            {
                TEST_ASSERT_TRUE(fake_timer_fire(&port));
            }
            TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
            assert_read_response((mb_mode_t)mode, 3);
            tearDown();
            setUp();
        }
    }
}

static void test_rtu_rx_bytes_restart_the_timer(void)
{
    start(MB_MODE_RTU);
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_RTU, 1, frame);
    TEST_ASSERT_FALSE(port.timer_en);
    TEST_ASSERT_FALSE(mb_port_on_rx_bytes(&mb, frame, 3));
    TEST_ASSERT_TRUE(port.timer_en);
    TEST_ASSERT_FALSE(mb_port_on_rx_bytes(&mb, &frame[3], (uint16_t)(n - 3)));
    TEST_ASSERT_TRUE(port.timer_en);
    TEST_ASSERT_FALSE(mb_event_pending(&mb));
    TEST_ASSERT_TRUE(fake_timer_fire(&port));
    TEST_ASSERT_TRUE(mb_event_pending(&mb));
}

static void test_rtu_rx_frame_needs_no_timer(void)
{
    start(MB_MODE_RTU);
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_RTU, 4, frame);
    TEST_ASSERT_TRUE(mb_port_on_rx_frame(&mb, frame, (uint16_t)n));
    TEST_ASSERT_FALSE(port.timer_en);
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
    assert_read_response(MB_MODE_RTU, 4);
}

static void test_rtu_rx_frame_after_partial_bytes(void)
{
    /* DMA delivered part of the frame earlier (half-transfer interrupt). */
    start(MB_MODE_RTU);
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_RTU, 2, frame);
    (void)mb_port_on_rx_bytes(&mb, frame, 4);
    fake_rx_frame(&port, &frame[4], n - 4);
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
    assert_read_response(MB_MODE_RTU, 2);
}

static void test_rtu_rx_frame_during_startup_is_dropped(void)
{
    mb_config_t cfg = {
        .mode = MB_MODE_RTU,
        .port = &ops,
        .port_ctx = &port,
        .callbacks = &callbacks,
        .user = &model,
        .slave_address = 1,
        .baud_rate = 19200,
    };
    TEST_ASSERT_EQUAL(MB_OK, mb_init(&mb, &cfg));
    TEST_ASSERT_EQUAL(MB_OK, mb_enable(&mb));
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_RTU, 1, frame);
    /* The bus was busy at start-up: this frame started before us. */
    fake_rx_frame(&port, frame, n);
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
    TEST_ASSERT_EQUAL_size_t(0, port.txlen);
    TEST_ASSERT_EQUAL_UINT(0, model.calls);
    /* The end of that frame counts as the start-up silence. */
    fake_rx_frame(&port, frame, n);
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
    assert_read_response(MB_MODE_RTU, 1);
}

static void test_rtu_rx_frame_with_bad_crc(void)
{
    start(MB_MODE_RTU);
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_RTU, 1, frame);
    frame[n - 1] ^= 0x55;
    fake_rx_frame(&port, frame, n);
    TEST_ASSERT_EQUAL(MB_EIO, fake_run(&port));
    TEST_ASSERT_EQUAL_size_t(0, port.txlen);
    TEST_ASSERT_TRUE(port.rx_en);
}

static void test_rtu_oversized_frame(void)
{
    start(MB_MODE_RTU);
    uint8_t big[300];
    memset(big, 0x01, sizeof(big));
    fake_rx_frame(&port, big, sizeof(big));
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
    TEST_ASSERT_EQUAL_size_t(0, port.txlen);
    /* still working */
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_RTU, 1, frame);
    fake_rx_frame(&port, frame, n);
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
    assert_read_response(MB_MODE_RTU, 1);
}

static void test_ascii_rx_frame(void)
{
    start(MB_MODE_ASCII);
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_ASCII, 2, frame);
    TEST_ASSERT_TRUE(mb_port_on_rx_frame(&mb, frame, (uint16_t)n));
    TEST_ASSERT_FALSE(port.timer_en);
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
    assert_read_response(MB_MODE_ASCII, 2);
}

static void test_ascii_rx_bytes_with_partial_frame_keep_timeout_running(void)
{
    start(MB_MODE_ASCII);
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_ASCII, 1, frame);
    (void)mb_port_on_rx_bytes(&mb, frame, (uint16_t)(n - 2)); /* without CR LF */
    TEST_ASSERT_TRUE(port.timer_en);
    TEST_ASSERT_TRUE(fake_timer_fire(&port)); /* character timeout */
    TEST_ASSERT_FALSE(port.timer_en);
    (void)mb_port_on_rx_bytes(&mb, &frame[n - 2], 2);
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
    TEST_ASSERT_EQUAL_size_t(0, port.txlen);
}

static void test_rx_arguments(void)
{
    start(MB_MODE_RTU);
    TEST_ASSERT_FALSE(mb_port_on_rx_bytes(&mb, NULL, 3));
    TEST_ASSERT_FALSE(mb_port_on_rx_bytes(&mb, (const uint8_t *)"x", 0));
    TEST_ASSERT_FALSE(mb_port_on_rx_frame(&mb, NULL, 3));
    TEST_ASSERT_FALSE(port.timer_en);
    /* an empty frame is just an end of frame */
    TEST_ASSERT_FALSE(mb_port_on_rx_frame(&mb, NULL, 0));
}

static void test_byte_and_block_receive_can_be_mixed(void)
{
    ops = fake_ops_buffered;
    ops.serial_get_byte = fake_ops.serial_get_byte;
    start(MB_MODE_RTU);
    uint8_t frame[64];
    size_t n = read_request(MB_MODE_RTU, 1, frame);
    port.buffered = false; /* fake_rx: one interrupt per character */
    fake_rx(&port, frame, 3);
    port.buffered = true;
    fake_rx_frame(&port, &frame[3], n - 3);
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
    assert_read_response(MB_MODE_RTU, 1);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_rtu_response_is_sent_in_one_block);
    RUN_TEST(test_ascii_response_is_sent_in_chunks);
    RUN_TEST(test_receiver_returns_only_after_the_last_block);
    RUN_TEST(test_rtu_back_to_receiving_after_tx_done);
    RUN_TEST(test_tx_empty_is_ignored_in_buffered_mode);
    RUN_TEST(test_spurious_tx_done_is_ignored);
    RUN_TEST(test_tx_done_is_ignored_in_byte_mode);
    RUN_TEST(test_send_failure_drops_the_response);
    RUN_TEST(test_ascii_send_failure_in_a_later_block);
    RUN_TEST(test_rx_bytes_in_any_block_size);
    RUN_TEST(test_rtu_rx_bytes_restart_the_timer);
    RUN_TEST(test_rtu_rx_frame_needs_no_timer);
    RUN_TEST(test_rtu_rx_frame_after_partial_bytes);
    RUN_TEST(test_rtu_rx_frame_during_startup_is_dropped);
    RUN_TEST(test_rtu_rx_frame_with_bad_crc);
    RUN_TEST(test_rtu_oversized_frame);
    RUN_TEST(test_ascii_rx_frame);
    RUN_TEST(test_ascii_rx_bytes_with_partial_frame_keep_timeout_running);
    RUN_TEST(test_rx_arguments);
    RUN_TEST(test_byte_and_block_receive_can_be_mixed);
    return UNITY_END();
}
