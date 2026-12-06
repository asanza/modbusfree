/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Coils: FC01 read, FC05 write single, FC15 write multiple.
 * Discrete inputs: FC02. Run over every transport.
 *
 * Model content: coil[i] = (i % 3 == 0), discrete[i] = (i % 5 == 0).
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

/* Expected packed bits for `n` model coils/discretes starting at `start`. */
static size_t pack(const bool *bits, uint16_t start, uint16_t n, uint8_t *out)
{
    size_t bytes = (size_t)(n + 7) / 8;
    memset(out, 0, bytes);
    for (uint16_t i = 0; i < n; i++)
    {
        if (bits[start + i])
        {
            out[i / 8] |= (uint8_t)(1u << (i % 8));
        }
    }
    return bytes;
}

static void check_read_bits(uint8_t fc, const bool *bits, uint16_t start, uint16_t n)
{
    uint8_t rsp[300];
    uint8_t exp[300];
    size_t bytes = pack(bits, start, n, exp);
    int len = xfer(BYTES(fc, BE(start), BE(n)), rsp);
    TEST_ASSERT_EQUAL_INT(2 + (int)bytes, len);
    TEST_ASSERT_EQUAL_HEX8(fc, rsp[0]);
    TEST_ASSERT_EQUAL_HEX8(bytes, rsp[1]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(exp, &rsp[2], bytes);
}

/* ------------------------------- FC01 -------------------------------- */

static void test_fc01_read_ten_coils(void)
{
    /* coils 0, 3, 6, 9 set */
    EXPECT_RSP(BYTES(0x01, BE(0), BE(10)), BYTES(0x01, 2, 0x49, 0x02));
    TEST_ASSERT_EQUAL(M_CALL_COILS, g_model.last.kind);
    TEST_ASSERT_EQUAL_UINT16(1, g_model.last.address);
    TEST_ASSERT_EQUAL_UINT16(10, g_model.last.count);
    TEST_ASSERT_EQUAL(0, g_model.last.write);
}

static void test_fc01_byte_boundaries(void)
{
    check_read_bits(0x01, g_model.coils, 0, 1);
    check_read_bits(0x01, g_model.coils, 1, 7);
    check_read_bits(0x01, g_model.coils, 0, 8);
    check_read_bits(0x01, g_model.coils, 5, 9);
    check_read_bits(0x01, g_model.coils, 17, 16);
    check_read_bits(0x01, g_model.coils, 100, 17);
}

static void test_fc01_read_1999_coils(void)
{
    check_read_bits(0x01, g_model.coils, 0, 1999);
}

static void test_fc01_read_2000_coils_is_the_maximum(void)
{
    /* The specification allows 1..2000 (0x7D0); 1.x rejected 2000. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    check_read_bits(0x01, g_model.coils, 0, 2000);
}

static void test_fc01_count_limits(void)
{
    EXPECT_EXCEPTION(BYTES(0x01, BE(0), BE(0)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x01, BE(0), BE(2001)), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc01_wrong_length_is_rejected(void)
{
    EXPECT_EXCEPTION(BYTES(0x01, BE(0), 1), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x01, BE(0), BE(1), 0), EX_ILLEGAL_DATA_VALUE);
}

static void test_fc01_unknown_coil_gives_illegal_address(void)
{
    EXPECT_EXCEPTION(BYTES(0x01, BE(2099), BE(2)), EX_ILLEGAL_DATA_ADDRESS);
}

static void test_fc01_callback_failure(void)
{
    g_model.fail_kind = M_CALL_COILS;
    g_model.fail_code = H_EIO;
    EXPECT_EXCEPTION(BYTES(0x01, BE(0), BE(1)), EX_SLAVE_DEVICE_FAILURE);
}

/* ------------------------------- FC05 -------------------------------- */

static void test_fc05_switch_coil_on(void)
{
    TEST_ASSERT_FALSE(g_model.coils[7]);
    EXPECT_RSP(BYTES(0x05, BE(7), 0xFF, 0x00), BYTES(0x05, BE(7), 0xFF, 0x00));
    TEST_ASSERT_TRUE(g_model.coils[7]);
    TEST_ASSERT_EQUAL_UINT16(8, g_model.last.address);
    TEST_ASSERT_EQUAL_UINT16(1, g_model.last.count);
    TEST_ASSERT_EQUAL(1, g_model.last.write);
}

static void test_fc05_switch_coil_off(void)
{
    TEST_ASSERT_TRUE(g_model.coils[6]);
    EXPECT_RSP(BYTES(0x05, BE(6), 0x00, 0x00), BYTES(0x05, BE(6), 0x00, 0x00));
    TEST_ASSERT_FALSE(g_model.coils[6]);
}

static void test_fc05_invalid_value_is_rejected(void)
{
    EXPECT_EXCEPTION(BYTES(0x05, BE(7), 0x12, 0x34), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x05, BE(7), 0xFF, 0x01), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x05, BE(7), 0x00, 0xFF), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x05, BE(7), 0x01, 0x00), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc05_wrong_length_is_rejected(void)
{
    EXPECT_EXCEPTION(BYTES(0x05, BE(7), 0xFF), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x05, BE(7), 0xFF, 0x00, 0x00), EX_ILLEGAL_DATA_VALUE);
}

static void test_fc05_unknown_coil_gives_illegal_address(void)
{
    EXPECT_EXCEPTION(BYTES(0x05, BE(2100), 0xFF, 0x00), EX_ILLEGAL_DATA_ADDRESS);
}

/* ------------------------------- FC15 -------------------------------- */

static void test_fc15_write_ten_coils(void)
{
    /* 0xCD = 1100 1101 -> c0=1 c1=0 c2=1 c3=1 c4=0 c5=0 c6=1 c7=1, c8=1 c9=0 */
    EXPECT_RSP(BYTES(0x0F, BE(0), BE(10), 2, 0xCD, 0x01), BYTES(0x0F, BE(0), BE(10)));
    static const bool exp[10] = {1, 0, 1, 1, 0, 0, 1, 1, 1, 0};
    for (int i = 0; i < 10; i++)
    {
        TEST_ASSERT_EQUAL_MESSAGE(exp[i], g_model.coils[i], "coil value");
    }
    /* coil 10 untouched (10 % 3 != 0) and coil 12 still set */
    TEST_ASSERT_FALSE(g_model.coils[10]);
    TEST_ASSERT_TRUE(g_model.coils[12]);
    TEST_ASSERT_EQUAL_UINT16(1, g_model.last.address);
    TEST_ASSERT_EQUAL_UINT16(10, g_model.last.count);
    TEST_ASSERT_EQUAL(1, g_model.last.write);
}

static void test_fc15_write_1968_coils_is_the_maximum(void)
{
    uint8_t req[260] = {0x0F, BE(0), BE(1968), 246};
    for (int i = 0; i < 246; i++)
    {
        req[6 + i] = 0xFF;
    }
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(5, xfer(req, 6 + 246, rsp));
    TEST_ASSERT_EQUAL_HEX8(0x0F, rsp[0]);
    TEST_ASSERT_TRUE(g_model.coils[1966]);  /* initially clear, written */
    TEST_ASSERT_TRUE(g_model.coils[1967]);  /* last written coil */
    TEST_ASSERT_FALSE(g_model.coils[1969]); /* initially clear, untouched */
}

static void test_fc15_count_limits(void)
{
    EXPECT_EXCEPTION(BYTES(0x0F, BE(0), BE(0), 0), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x0F, BE(0), BE(1969), 247, 0xFF), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc15_byte_count_must_match_coil_count(void)
{
    EXPECT_EXCEPTION(BYTES(0x0F, BE(0), BE(10), 1, 0xCD), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x0F, BE(0), BE(8), 2, 0xCD, 0x00), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc15_too_short_is_rejected(void)
{
    EXPECT_EXCEPTION(BYTES(0x0F, BE(0), BE(1)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x0F, BE(0)), EX_ILLEGAL_DATA_VALUE);
}

static void test_fc15_byte_count_must_match_frame_length(void)
{
    /* 1.x took the missing byte from stale buffer content. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    EXPECT_EXCEPTION(BYTES(0x0F, BE(0), BE(16), 2, 0xFF), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x0F, BE(0), BE(8), 1, 0xFF, 0xFF), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x0F, BE(0), BE(1), 1), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc15_unknown_coil_gives_illegal_address(void)
{
    EXPECT_EXCEPTION(BYTES(0x0F, BE(2095), BE(9), 2, 0xFF, 0x01), EX_ILLEGAL_DATA_ADDRESS);
}

/* ------------------------------- FC02 -------------------------------- */

static void test_fc02_read_ten_discrete_inputs(void)
{
    /* inputs 0 and 5 set */
    EXPECT_RSP(BYTES(0x02, BE(0), BE(10)), BYTES(0x02, 2, 0x21, 0x00));
    TEST_ASSERT_EQUAL(M_CALL_DISCRETE, g_model.last.kind);
    TEST_ASSERT_EQUAL_UINT16(1, g_model.last.address);
    TEST_ASSERT_EQUAL_UINT16(10, g_model.last.count);
}

static void test_fc02_byte_boundaries(void)
{
    check_read_bits(0x02, g_model.discrete, 0, 1);
    check_read_bits(0x02, g_model.discrete, 3, 8);
    check_read_bits(0x02, g_model.discrete, 9, 9);
    check_read_bits(0x02, g_model.discrete, 1000, 999);
}

static void test_fc02_read_2000_inputs_is_the_maximum(void)
{
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    check_read_bits(0x02, g_model.discrete, 0, 2000);
}

static void test_fc02_count_and_length_limits(void)
{
    EXPECT_EXCEPTION(BYTES(0x02, BE(0), BE(0)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x02, BE(0), BE(2001)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x02, BE(0), 1), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc02_unknown_input_gives_illegal_address(void)
{
    EXPECT_EXCEPTION(BYTES(0x02, BE(2100), BE(1)), EX_ILLEGAL_DATA_ADDRESS);
}

static void test_fc02_callback_failure(void)
{
    g_model.fail_kind = M_CALL_DISCRETE;
    g_model.fail_code = H_EINVAL;
    EXPECT_EXCEPTION(BYTES(0x02, BE(0), BE(1)), EX_SLAVE_DEVICE_FAILURE);
}

static void test_coil_address_wrap_is_rejected(void)
{
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    EXPECT_EXCEPTION(BYTES(0x01, BE(0xFFFF), BE(1)), EX_ILLEGAL_DATA_ADDRESS);
    EXPECT_EXCEPTION(BYTES(0x02, BE(0xFFF8), BE(16)), EX_ILLEGAL_DATA_ADDRESS);
    EXPECT_EXCEPTION(BYTES(0x05, BE(0xFFFF), 0xFF, 0x00), EX_ILLEGAL_DATA_ADDRESS);
    EXPECT_EXCEPTION(BYTES(0x0F, BE(0xFFFF), BE(1), 1, 0x01), EX_ILLEGAL_DATA_ADDRESS);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

int main(void)
{
    UNITY_BEGIN();
    FOR_EACH_MODE({
        RUN_TEST(test_fc01_read_ten_coils);
        RUN_TEST(test_fc01_byte_boundaries);
        RUN_TEST(test_fc01_read_1999_coils);
        RUN_TEST(test_fc01_read_2000_coils_is_the_maximum);
        RUN_TEST(test_fc01_count_limits);
        RUN_TEST(test_fc01_wrong_length_is_rejected);
        RUN_TEST(test_fc01_unknown_coil_gives_illegal_address);
        RUN_TEST(test_fc01_callback_failure);
        RUN_TEST(test_fc05_switch_coil_on);
        RUN_TEST(test_fc05_switch_coil_off);
        RUN_TEST(test_fc05_invalid_value_is_rejected);
        RUN_TEST(test_fc05_wrong_length_is_rejected);
        RUN_TEST(test_fc05_unknown_coil_gives_illegal_address);
        RUN_TEST(test_fc15_write_ten_coils);
        RUN_TEST(test_fc15_write_1968_coils_is_the_maximum);
        RUN_TEST(test_fc15_count_limits);
        RUN_TEST(test_fc15_byte_count_must_match_coil_count);
        RUN_TEST(test_fc15_too_short_is_rejected);
        RUN_TEST(test_fc15_byte_count_must_match_frame_length);
        RUN_TEST(test_fc15_unknown_coil_gives_illegal_address);
        RUN_TEST(test_fc02_read_ten_discrete_inputs);
        RUN_TEST(test_fc02_byte_boundaries);
        RUN_TEST(test_fc02_read_2000_inputs_is_the_maximum);
        RUN_TEST(test_fc02_count_and_length_limits);
        RUN_TEST(test_fc02_unknown_input_gives_illegal_address);
        RUN_TEST(test_fc02_callback_failure);
        RUN_TEST(test_coil_address_wrap_is_rejected);
    });
    return UNITY_END();
}
