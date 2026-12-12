/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * SR-07: a request is executed exactly as it was received and checked.
 *
 * The serial receiver stays enabled between "frame received" and "execute",
 * and the request is executed from the receive buffer. Characters that
 * arrive in that window (a second master, a master that timed out and moved
 * on to the next slave, noise, or an attacker on the bus) used to replace
 * the checked request before it ran. Now they are dropped while a request
 * is held, and the response is dropped because the master has moved on.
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

/* FC06: write 0x1111 to register 0 of the default slave. */
static const uint8_t write_reg0[] = {0x06, 0x00, 0x00, 0x11, 0x11};

/* Bytes of a frame for slave 0x0B that writes 0xBEEF to register 5. It has
 * no CRC or LRC and is still being received when the stack executes. */
static const uint8_t other_slave[] = {0x0B, 0x06, 0x00, 0x05, 0xBE, 0xEF};

static void receive_checked_request(void)
{
    uint8_t frame[64];
    size_t n = h_mode() == H_RTU
                   ? rtu_frame(H_DEFAULT_ADDRESS, write_reg0, sizeof(write_reg0), frame)
                   : ascii_frame(H_DEFAULT_ADDRESS, write_reg0, sizeof(write_reg0), frame);
    h_rx_bytes(frame, n);
    if (h_mode() == H_RTU)
    {
        TEST_ASSERT_TRUE(h_timer_fire()); /* t3.5: frame complete */
    }
    TEST_ASSERT_EQUAL(H_OK, h_poll()); /* CRC/LRC and address checked, execute posted */
}

static void start_another_frame(void)
{
    if (h_mode() == H_RTU)
    {
        h_rx_bytes(other_slave, sizeof(other_slave));
    }
    else
    {
        uint8_t hex[2 * sizeof(other_slave) + 1];
        hex[0] = ':';
        size_t n = 1 + ascii_hex(other_slave, sizeof(other_slave), &hex[1]);
        h_rx_bytes(hex, n);
    }
}

static void test_bytes_received_before_execution_do_not_change_the_request(void)
{
    if (h_mode() == H_TCP)
    {
        TEST_IGNORE_MESSAGE("serial line only");
    }
    receive_checked_request();
    start_another_frame();
    (void)h_poll(); /* execute */

    /* Register 5 was only named in an unchecked frame for another slave. */
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x1005, g_model.holding[5],
                                    "a frame that was never checked was executed");
    /* The checked request is executed as it was received. */
    TEST_ASSERT_EQUAL_HEX16(0x1111, g_model.holding[0]);
    TEST_ASSERT_EQUAL(1, g_model.calls);
}

static void test_response_is_dropped_and_the_next_request_answered(void)
{
    if (h_mode() == H_TCP)
    {
        TEST_IGNORE_MESSAGE("serial line only");
    }
    receive_checked_request();
    start_another_frame();
    TEST_ASSERT_EQUAL(H_EIO, h_poll()); /* executed, response dropped */
    TEST_ASSERT_FALSE(h_serial_tx_enabled());
    TEST_ASSERT_EQUAL(0, h_tx_len());

    /* The rest of the interrupted frame and its gap, then a new request. */
    (void)h_timer_fire();
    (void)h_run();
    h_tx_clear();
    EXPECT_RSP(BYTES(0x03, 0x00, 0x00, 0x00, 0x01), BYTES(0x03, 2, 0x11, 0x11));
}

static void test_dropped_frames_release_the_buffer(void)
{
    if (h_mode() == H_TCP)
    {
        TEST_IGNORE_MESSAGE("serial line only");
    }
    /* A frame for another slave, a broadcast and a frame with a bad
     * checksum are all held and then released without a response. */
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(-1, h_transact(0x0B, write_reg0, sizeof(write_reg0), rsp, sizeof(rsp)));
    TEST_ASSERT_EQUAL_INT(-1, h_transact(0x00, write_reg0, sizeof(write_reg0), rsp, sizeof(rsp)));
    TEST_ASSERT_EQUAL_HEX16(0x1111, g_model.holding[0]);
    static const uint8_t bad[] = {H_DEFAULT_ADDRESS, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00};
    if (h_mode() == H_RTU)
    {
        h_rx_bytes(bad, sizeof(bad));
    }
    else
    {
        uint8_t hex[2 * sizeof(bad) + 3];
        hex[0] = ':';
        size_t n = 1 + ascii_hex(bad, sizeof(bad), &hex[1]);
        hex[n++] = '\r';
        hex[n++] = '\n';
        h_rx_bytes(hex, n);
    }
    (void)h_timer_fire();
    (void)h_run();
    TEST_ASSERT_EQUAL(0, h_tx_len());
    EXPECT_RSP(BYTES(0x03, 0x00, 0x00, 0x00, 0x01), BYTES(0x03, 2, 0x11, 0x11));
}

int main(void)
{
    UNITY_BEGIN();
    FOR_EACH_MODE({
        RUN_TEST(test_bytes_received_before_execution_do_not_change_the_request);
        RUN_TEST(test_response_is_dropped_and_the_next_request_answered);
        RUN_TEST(test_dropped_frames_release_the_buffer);
    });
    return UNITY_END();
}
