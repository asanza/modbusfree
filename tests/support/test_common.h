/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Helpers shared by the behavioural tests.
 */
#ifndef TEST_COMMON_H
#define TEST_COMMON_H

#include "frames.h"
#include "harness.h"
#include "model.h"
#include "unity.h"

#include <stdio.h>
#include <string.h>

/* Byte array literal plus its length, for use as two function arguments. */
#define BYTES(...) ((const uint8_t[]){__VA_ARGS__}), sizeof((const uint8_t[]){__VA_ARGS__})

/* Requests and responses are given as BYTES(...) or as `array, length`. */

/* Sends `req` to the default slave and checks the response is exactly `exp`. */
#define EXPECT_RSP(...) expect_rsp(__LINE__, __VA_ARGS__)
/* EXPECT_EXCEPTION(req, code): the response is the exception { fc | 0x80, code }. */
#define EXPECT_EXCEPTION(...) expect_exception(__LINE__, __VA_ARGS__)
/* EXPECT_NO_RSP(req): there is no response at all. */
#define EXPECT_NO_RSP(...) expect_no_rsp(__LINE__, __VA_ARGS__)

static inline int xfer(const uint8_t *req, size_t len, uint8_t *rsp)
{
    return h_transact(H_DEFAULT_ADDRESS, req, len, rsp, 300);
}

static inline void expect_rsp(int line, const uint8_t *req, size_t len, const uint8_t *exp,
                              size_t elen)
{
    uint8_t rsp[300];
    int n = xfer(req, len, rsp);
    UNITY_TEST_ASSERT(n >= 0, line, "no response");
    UNITY_TEST_ASSERT_EQUAL_INT((int)elen, n, line, "response length");
    UNITY_TEST_ASSERT_EQUAL_HEX8_ARRAY(exp, rsp, elen, line, "response bytes");
}

static inline void expect_exception(int line, const uint8_t *req, size_t len, uint8_t code)
{
    uint8_t rsp[300];
    int n = xfer(req, len, rsp);
    UNITY_TEST_ASSERT(n >= 0, line, "no response");
    UNITY_TEST_ASSERT_EQUAL_INT(2, n, line, "exception response length");
    UNITY_TEST_ASSERT_EQUAL_HEX8(req[0] | 0x80, rsp[0], line, "exception function code");
    UNITY_TEST_ASSERT_EQUAL_HEX8(code, rsp[1], line, "exception code");
}

static inline void expect_no_rsp(int line, const uint8_t *req, size_t len)
{
    uint8_t rsp[300];
    int n = xfer(req, len, rsp);
    UNITY_TEST_ASSERT_EQUAL_INT(-1, n, line, "unexpected response");
}

/* Exception codes. */
#define EX_ILLEGAL_FUNCTION 0x01
#define EX_ILLEGAL_DATA_ADDRESS 0x02
#define EX_ILLEGAL_DATA_VALUE 0x03
#define EX_SLAVE_DEVICE_FAILURE 0x04
#define EX_SLAVE_BUSY 0x06

/* ------------------------- running in each mode ------------------------- */

/* Mode used by setUp() in files that run their tests in every transport. */
extern h_mode_t g_test_mode;

static inline const char *mode_name(h_mode_t m)
{
    return m == H_RTU ? "RTU" : m == H_ASCII ? "ASCII" : "TCP";
}

/* Runs `body` (a block of RUN_TEST calls) once per transport. */
#define FOR_EACH_MODE(body)                                                                        \
    do                                                                                             \
    {                                                                                              \
        static const h_mode_t modes_[] = {H_RTU, H_ASCII, H_TCP};                                  \
        for (size_t mi_ = 0; mi_ < 3; mi_++)                                                       \
        {                                                                                          \
            g_test_mode = modes_[mi_];                                                             \
            printf("--- %s ---\n", mode_name(g_test_mode));                                        \
            body                                                                                   \
        }                                                                                          \
    } while (0)

#define SERIAL_ONLY()                                                                              \
    do                                                                                             \
    {                                                                                              \
        if (h_mode() == H_TCP)                                                                     \
        {                                                                                          \
            TEST_IGNORE_MESSAGE("serial line only");                                               \
        }                                                                                          \
    } while (0)

/* Encodes a big endian 16 bit value as two bytes. */
#define BE(v) (uint8_t)(((v) >> 8) & 0xFF), (uint8_t)((v) & 0xFF)

#endif
