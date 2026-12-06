/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Randomised requests. The suite is built with AddressSanitizer and
 * UndefinedBehaviorSanitizer, so out of bounds accesses fail the run. Each
 * response must be either a normal response (same function code) or a
 * well-formed exception.
 */
#include "test_common.h"

h_mode_t g_test_mode;

static uint32_t rng_state;

static uint32_t rnd(void)
{
    /* xorshift32: deterministic across platforms */
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

void setUp(void)
{
    rng_state = 0x12345678u;
    h_setup(g_test_mode, H_DEFAULT_ADDRESS, H_DEFAULT_BAUD);
}

void tearDown(void)
{
    h_teardown();
}

static void check_response(const uint8_t *req, size_t len)
{
    uint8_t rsp[300];
    int n = xfer(req, len, rsp);
    TEST_ASSERT_TRUE_MESSAGE(n >= 1, "no response to a unicast request");
    if (rsp[0] == (req[0] | 0x80) && (req[0] & 0x80) == 0)
    {
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, n, "exception length");
        TEST_ASSERT_TRUE_MESSAGE(rsp[1] >= 1 && rsp[1] <= 6, "exception code");
    }
    else
    {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(req[0], rsp[0], "function code");
    }
}

static const uint8_t function_codes[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
                                         0x0F, 0x10, 0x11, 0x14, 0x15, 0x17};

static void test_random_bytes(void)
{
    uint8_t req[253];
    for (int i = 0; i < 3000; i++)
    {
        size_t len = 1 + rnd() % 253;
        for (size_t k = 0; k < len; k++)
        {
            req[k] = (uint8_t)rnd();
        }
        req[0] = function_codes[rnd() % sizeof(function_codes)];
        check_response(req, len);
    }
}

static void test_plausible_requests(void)
{
    /* Valid looking headers with random counts and lengths. */
    uint8_t req[253];
    for (int i = 0; i < 3000; i++)
    {
        uint8_t fc = function_codes[rnd() % sizeof(function_codes)];
        uint16_t addr = (uint16_t)(rnd() % 3 == 0 ? rnd() : rnd() % 400);
        uint16_t count = (uint16_t)(rnd() % 4 == 0 ? rnd() : rnd() % 260);
        size_t k = 0;
        req[k++] = fc;
        if (fc == 0x14 || fc == 0x15)
        {
            req[k++] = (uint8_t)(7 + (rnd() % 2 ? 2 * count : rnd()));
            req[k++] = rnd() % 8 ? 6 : (uint8_t)rnd();
            req[k++] = 0;
            req[k++] = (uint8_t)(rnd() % 5);
        }
        req[k++] = (uint8_t)(addr >> 8);
        req[k++] = (uint8_t)addr;
        req[k++] = (uint8_t)(count >> 8);
        req[k++] = (uint8_t)count;
        if (fc == 0x17)
        {
            req[k++] = (uint8_t)(addr >> 8);
            req[k++] = (uint8_t)addr;
            req[k++] = 0;
            req[k++] = (uint8_t)(rnd() % 130);
        }
        size_t extra = rnd() % 4 == 0 ? rnd() % (253 - k) : 0;
        if (fc == 0x0F || fc == 0x10 || fc == 0x17)
        {
            uint8_t bc =
                (uint8_t)(rnd() % 3 == 0 ? rnd() : (fc == 0x0F ? (count + 7u) / 8u : 2u * count));
            req[k++] = bc;
            extra = rnd() % 2 ? (bc <= 253 - k ? bc : 253 - k) : rnd() % (253 - k);
        }
        for (size_t e = 0; e < extra && k < sizeof(req); e++)
        {
            req[k++] = (uint8_t)rnd();
        }
        check_response(req, k);
    }
}

static void test_random_noise_on_the_line(void)
{
    if (h_mode() == H_TCP)
    {
        TEST_IGNORE_MESSAGE("serial line only");
    }
    /* In ASCII mode this hit an assert() in FreeModbus 1.x, see
     * test_ascii.c: test_timeout_after_aborted_frame. */
    uint8_t noise[600];
    for (int i = 0; i < 300; i++)
    {
        size_t len = rnd() % sizeof(noise);
        for (size_t k = 0; k < len; k++)
        {
            noise[k] = (uint8_t)rnd();
            if (h_mode() == H_ASCII && rnd() % 2)
            {
                noise[k] = (uint8_t) ":0123456789ABCDEF\r\n"[rnd() % 19];
            }
        }
        h_rx_bytes(noise, len);
        (void)h_timer_fire();
        (void)h_run();
        /* Whatever happened, the next proper request must be answered. */
        (void)h_timer_fire();
        h_tx_clear();
        EXPECT_RSP(BYTES(0x03, BE(7), BE(1)), BYTES(0x03, 2, BE(0x1007)));
    }
}

int main(void)
{
    UNITY_BEGIN();
    FOR_EACH_MODE({
        RUN_TEST(test_random_bytes);
        RUN_TEST(test_plausible_requests);
        RUN_TEST(test_random_noise_on_the_line);
    });
    return UNITY_END();
}
