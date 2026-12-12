/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * SR-07: a request is executed exactly as it was received and checked.
 *
 * The serial receiver stays enabled between "frame received" and "execute",
 * and writes into the same buffer the request is executed from. Characters
 * that arrive in that window (a second master, a master that timed out and
 * moved on to the next slave, noise, or an attacker on the bus) replace the
 * checked request before it runs. These tests fail until that is fixed.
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
    /* Executing the checked request instead, or dropping it, is fine. */
    TEST_ASSERT_TRUE(g_model.holding[0] == 0x1111 || g_model.holding[0] == 0x1000);
}

int main(void)
{
    UNITY_BEGIN();
    FOR_EACH_MODE({ RUN_TEST(test_bytes_received_before_execution_do_not_change_the_request); });
    return UNITY_END();
}
