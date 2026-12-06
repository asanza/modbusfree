/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * CRC-16 and the bit packing helpers.
 */
#include "frames.h"
#include "unity.h"

#include "modbusfree.h"
#include "mb_crc.h"

#include <stdlib.h>
#include <string.h>

void setUp(void)
{
}

void tearDown(void)
{
}

/* ------------------------------- CRC-16 -------------------------------- */

static void test_crc_check_value(void)
{
    /* CRC-16/MODBUS check value */
    TEST_ASSERT_EQUAL_HEX16(0x4B37, mb_crc16((const uint8_t *)"123456789", 9));
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, mb_crc16(NULL, 0));
}

static void test_crc_matches_bitwise_reference(void)
{
    uint8_t data[256];
    uint32_t x = 1;
    for (int round = 0; round < 500; round++)
    {
        uint16_t len = (uint16_t)(round % 257);
        for (uint16_t i = 0; i < len; i++)
        {
            x = x * 1664525u + 1013904223u;
            data[i] = (uint8_t)(x >> 24);
        }
        TEST_ASSERT_EQUAL_HEX16(ref_crc16(data, len), mb_crc16(data, len));
    }
}

static void test_crc_of_frame_with_crc_is_zero(void)
{
    uint8_t frame[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x01, 0x84, 0x0A};
    TEST_ASSERT_EQUAL_HEX16(0, mb_crc16(frame, sizeof(frame)));
    frame[3] ^= 0x01;
    TEST_ASSERT_NOT_EQUAL(0, mb_crc16(frame, sizeof(frame)));
}

/* -------------------------------- bits --------------------------------- */

static uint8_t ref_get(const uint8_t *buf, unsigned bit)
{
    return (uint8_t)((buf[bit / 8] >> (bit % 8)) & 1);
}

static void test_set_and_get_every_offset_and_width(void)
{
    for (unsigned offset = 0; offset < 24; offset++)
    {
        for (uint8_t nbits = 1; nbits <= 8; nbits++)
        {
            for (unsigned value = 0; value < 256; value += 37)
            {
                uint8_t buf[5] = {0xA5, 0x5A, 0xC3, 0x3C, 0x99};
                uint8_t before[5];
                memcpy(before, buf, sizeof(buf));
                mb_util_set_bits(buf, (uint16_t)offset, nbits, (uint8_t)value);

                for (unsigned bit = 0; bit < 40; bit++)
                {
                    uint8_t expected = (bit >= offset && bit < offset + nbits)
                                           ? (uint8_t)((value >> (bit - offset)) & 1)
                                           : ref_get(before, bit);
                    TEST_ASSERT_EQUAL_UINT8(expected, ref_get(buf, bit));
                }
                uint8_t mask = (uint8_t)((1u << nbits) - 1);
                TEST_ASSERT_EQUAL_HEX8(value & mask,
                                       mb_util_get_bits(buf, (uint16_t)offset, nbits));
            }
        }
    }
}

static void test_no_access_past_the_last_byte(void)
{
    /* 1.x always read and wrote buf[byte + 1], one past the end of an
     * exactly sized buffer. AddressSanitizer catches it here. */
    uint8_t *one = malloc(1);
    TEST_ASSERT_NOT_NULL(one);
    *one = 0;
    for (uint16_t offset = 0; offset < 8; offset++)
    {
        uint8_t nbits = (uint8_t)(8 - offset);
        mb_util_set_bits(one, offset, nbits, 0xFF);
        TEST_ASSERT_EQUAL_HEX8((1u << nbits) - 1, mb_util_get_bits(one, offset, nbits));
    }
    TEST_ASSERT_EQUAL_HEX8(0xFF, *one);
    free(one);

    uint8_t *two = malloc(2);
    TEST_ASSERT_NOT_NULL(two);
    two[0] = 0;
    two[1] = 0;
    mb_util_set_bits(two, 12, 4, 0xF);
    mb_util_set_bits(two, 6, 4, 0xF);
    TEST_ASSERT_EQUAL_HEX8(0xC0, two[0]);
    TEST_ASSERT_EQUAL_HEX8(0xF3, two[1]);
    TEST_ASSERT_EQUAL_HEX8(0xF, mb_util_get_bits(two, 12, 4));
    free(two);
}

static void test_value_bits_above_width_are_ignored(void)
{
    uint8_t buf[2] = {0, 0};
    mb_util_set_bits(buf, 3, 2, 0xFF);
    TEST_ASSERT_EQUAL_HEX8(0x18, buf[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00, buf[1]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_crc_check_value);
    RUN_TEST(test_crc_matches_bitwise_reference);
    RUN_TEST(test_crc_of_frame_with_crc_is_zero);
    RUN_TEST(test_set_and_get_every_offset_and_width);
    RUN_TEST(test_no_access_past_the_last_byte);
    RUN_TEST(test_value_bits_above_width_are_ignored);
    return UNITY_END();
}
