/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * SR-07: a request is executed exactly as it was received and checked.
 *
 * On a serial line the receiver stays enabled after a frame is complete,
 * and the request is executed from the receive buffer. Characters that
 * arrive before mb_poll() has answered (a master that timed out and moved
 * on, a second master, noise, an attacker) used to be stored over the
 * request. Now:
 *  - while the request only waits for mb_poll(), a new frame cancels it and
 *    is received normally (the master has given up on the old one);
 *  - while it executes, the buffer is not touched; a new frame is followed
 *    without being stored, and if it is a valid request for this slave it
 *    is answered with exception 06 (slave busy) afterwards.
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

#define SERIAL_ONLY()                                                                              \
    do                                                                                             \
    {                                                                                              \
        if (h_mode() == H_TCP)                                                                     \
        {                                                                                          \
            TEST_IGNORE_MESSAGE("serial line only");                                               \
        }                                                                                          \
    } while (0)

/* FC06: write 0x1111 to register 0. */
static const uint8_t write_reg0[] = {0x06, 0x00, 0x00, 0x11, 0x11};
/* FC06: write 0xBEEF to register 5. */
static const uint8_t write_reg5[] = {0x06, 0x00, 0x05, 0xBE, 0xEF};
/* FC03: read register 0. */
static const uint8_t read_reg0[] = {0x03, 0x00, 0x00, 0x00, 0x01};

/* A complete frame in the framing of the current mode. */
static size_t frame(uint8_t address, const uint8_t *pdu, size_t len, uint8_t *out)
{
    return h_mode() == H_RTU ? rtu_frame(address, pdu, len, out)
                             : ascii_frame(address, pdu, len, out);
}

/* The frame has been received and checked for completeness, but mb_poll()
 * has not run yet. */
static void receive(uint8_t address, const uint8_t *pdu, size_t len)
{
    uint8_t f[64];
    h_rx_bytes(f, frame(address, pdu, len, f));
    if (h_mode() == H_RTU)
    {
        TEST_ASSERT_TRUE(h_timer_fire()); /* t3.5: frame complete */
    }
}

/* Characters of an unchecked frame for slave 0x0B (no CRC/LRC, no end). */
static void start_unchecked_frame(void)
{
    static const uint8_t raw[] = {0x0B, 0x06, 0x00, 0x05, 0xBE, 0xEF};
    if (h_mode() == H_RTU)
    {
        h_rx_bytes(raw, sizeof(raw));
    }
    else
    {
        uint8_t hex[2 * sizeof(raw) + 1] = {':'};
        h_rx_bytes(hex, 1 + ascii_hex(raw, sizeof(raw), &hex[1]));
    }
}

/* Ends whatever frame is on the line: t3.5 (RTU) or the character timeout
 * (ASCII). */
static void end_of_line_activity(void)
{
    (void)h_timer_fire();
}

/* ------------------------- request still waiting ------------------------- */

static void test_new_frame_cancels_a_waiting_request(void)
{
    SERIAL_ONLY();
    receive(H_DEFAULT_ADDRESS, write_reg0, sizeof(write_reg0));
    /* The master gave up on it and sends the next request. */
    h_tx_clear();
    receive(H_DEFAULT_ADDRESS, write_reg5, sizeof(write_reg5));
    TEST_ASSERT_EQUAL(H_OK, h_run());

    TEST_ASSERT_EQUAL_HEX16(0x1000, g_model.holding[0]); /* cancelled, not executed */
    TEST_ASSERT_EQUAL_HEX16(0xBEEF, g_model.holding[5]);
    TEST_ASSERT_EQUAL(1, g_model.calls);
    TEST_ASSERT_TRUE(h_tx_len() > 0); /* the new request is answered */
    TEST_ASSERT_EQUAL_UINT32(1, h_stats().cancelled);
}

static void test_unchecked_characters_never_run(void)
{
    SERIAL_ONLY();
    receive(H_DEFAULT_ADDRESS, write_reg0, sizeof(write_reg0));
    start_unchecked_frame();
    TEST_ASSERT_EQUAL(H_OK, h_poll()); /* the waiting request is gone */
    end_of_line_activity();
    (void)h_run(); /* the unchecked frame fails its checksum */

    TEST_ASSERT_EQUAL_HEX16(0x1000, g_model.holding[0]);
    TEST_ASSERT_EQUAL_HEX16(0x1005, g_model.holding[5]);
    TEST_ASSERT_EQUAL(0, g_model.calls);
    TEST_ASSERT_EQUAL(0, h_tx_len());

    /* and the line works afterwards */
    EXPECT_RSP(read_reg0, sizeof(read_reg0), BYTES(0x03, 2, 0x10, 0x00));
}

/* -------------------------- request executing --------------------------- */

static void test_characters_during_execution_do_not_change_the_request(void)
{
    SERIAL_ONLY();
    h_during_next_callback(start_unchecked_frame);
    receive(H_DEFAULT_ADDRESS, write_reg0, sizeof(write_reg0));
    TEST_ASSERT_EQUAL(H_EIO, h_run()); /* executed; response dropped */

    TEST_ASSERT_EQUAL_HEX16(0x1111, g_model.holding[0]); /* exactly as checked */
    TEST_ASSERT_EQUAL_HEX16(0x1005, g_model.holding[5]);
    TEST_ASSERT_EQUAL(1, g_model.calls);
    TEST_ASSERT_EQUAL(0, h_tx_len());
    TEST_ASSERT_EQUAL_UINT32(1, h_stats().dropped);

    /* The unchecked frame ends without a valid checksum: no busy reply. */
    end_of_line_activity();
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(0, h_tx_len());
    EXPECT_RSP(read_reg0, sizeof(read_reg0), BYTES(0x03, 2, 0x11, 0x11));
}

static void deliver_read_request(void)
{
    receive(H_DEFAULT_ADDRESS, read_reg0, sizeof(read_reg0));
}

static void test_request_during_execution_is_answered_busy(void)
{
    SERIAL_ONLY();
    h_during_next_callback(deliver_read_request);
    receive(H_DEFAULT_ADDRESS, write_reg0, sizeof(write_reg0));
    h_tx_clear();
    (void)h_run();

    TEST_ASSERT_EQUAL_HEX16(0x1111, g_model.holding[0]);
    TEST_ASSERT_EQUAL(1, g_model.calls); /* the read was not executed */
    /* The only answer is "busy" for the read: the write's response was
     * dropped because the master had moved on. */
    uint8_t expected[16];
    size_t n = frame(H_DEFAULT_ADDRESS, BYTES(0x83, 0x06), expected);
    TEST_ASSERT_EQUAL(n, h_tx_len());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, h_tx_data(), n);
    h_stats_t s = h_stats();
    TEST_ASSERT_EQUAL_UINT32(1, s.busy);
    TEST_ASSERT_EQUAL_UINT32(1, s.dropped);
    TEST_ASSERT_EQUAL_UINT32(2, s.server_messages);

    /* The master repeats the read and gets its answer. */
    EXPECT_RSP(read_reg0, sizeof(read_reg0), BYTES(0x03, 2, 0x11, 0x11));
}

static uint8_t g_half[64];
static size_t g_half_len;

static void deliver_first_half(void)
{
    uint8_t f[64];
    size_t n = frame(H_DEFAULT_ADDRESS, read_reg0, sizeof(read_reg0), f);
    g_half_len = n - n / 2;
    memcpy(g_half, &f[n / 2], g_half_len);
    h_rx_bytes(f, n / 2);
}

static void test_request_still_arriving_after_execution_is_answered_busy(void)
{
    SERIAL_ONLY();
    h_during_next_callback(deliver_first_half);
    receive(H_DEFAULT_ADDRESS, write_reg0, sizeof(write_reg0));
    h_tx_clear();
    TEST_ASSERT_EQUAL(H_EIO, h_run()); /* response dropped, frame still arriving */
    TEST_ASSERT_EQUAL(0, h_tx_len());

    h_rx_bytes(g_half, g_half_len);
    if (h_mode() == H_RTU)
    {
        TEST_ASSERT_TRUE(h_timer_fire());
    }
    TEST_ASSERT_EQUAL(H_OK, h_run());
    uint8_t expected[16];
    size_t n = frame(H_DEFAULT_ADDRESS, BYTES(0x83, 0x06), expected);
    TEST_ASSERT_EQUAL(n, h_tx_len());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, h_tx_data(), n);
    TEST_ASSERT_EQUAL(1, g_model.calls);
}

static void deliver_request_for_other_slave(void)
{
    uint8_t f[64];
    h_rx_bytes(f, frame(0x0B, read_reg0, sizeof(read_reg0), f));
    if (h_mode() == H_RTU)
    {
        TEST_ASSERT_TRUE(h_timer_fire());
    }
}

static void test_request_for_another_slave_during_execution_is_ignored(void)
{
    SERIAL_ONLY();
    h_during_next_callback(deliver_request_for_other_slave);
    receive(H_DEFAULT_ADDRESS, write_reg0, sizeof(write_reg0));
    h_tx_clear();
    (void)h_run();
    TEST_ASSERT_EQUAL(0, h_tx_len());
    TEST_ASSERT_EQUAL_UINT32(0, h_stats().busy);
    EXPECT_RSP(read_reg0, sizeof(read_reg0), BYTES(0x03, 2, 0x11, 0x11));
}

static void deliver_broadcast(void)
{
    uint8_t f[64];
    h_rx_bytes(f, frame(0, write_reg5, sizeof(write_reg5), f));
    if (h_mode() == H_RTU)
    {
        TEST_ASSERT_TRUE(h_timer_fire());
    }
}

static void test_broadcast_during_execution_is_counted_as_cancelled(void)
{
    SERIAL_ONLY();
    h_during_next_callback(deliver_broadcast);
    receive(H_DEFAULT_ADDRESS, write_reg0, sizeof(write_reg0));
    (void)h_run();
    TEST_ASSERT_EQUAL_HEX16(0x1005, g_model.holding[5]);
    TEST_ASSERT_EQUAL_UINT32(1, h_stats().cancelled);
}

/* ------------------------------ release ------------------------------ */

static void test_dropped_frames_release_the_buffer(void)
{
    SERIAL_ONLY();
    /* A frame for another slave, a broadcast and a frame with a bad
     * checksum are all released without a response. */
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
    EXPECT_RSP(read_reg0, sizeof(read_reg0), BYTES(0x03, 2, 0x11, 0x11));
}

int main(void)
{
    UNITY_BEGIN();
    FOR_EACH_MODE({
        RUN_TEST(test_new_frame_cancels_a_waiting_request);
        RUN_TEST(test_unchecked_characters_never_run);
        RUN_TEST(test_characters_during_execution_do_not_change_the_request);
        RUN_TEST(test_request_during_execution_is_answered_busy);
        RUN_TEST(test_request_still_arriving_after_execution_is_answered_busy);
        RUN_TEST(test_request_for_another_slave_during_execution_is_ignored);
        RUN_TEST(test_broadcast_during_execution_is_counted_as_cancelled);
        RUN_TEST(test_dropped_frames_release_the_buffer);
    });
    return UNITY_END();
}
