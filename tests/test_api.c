/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Life cycle: init argument checks and the enable/disable/close state machine.
 */
#include "test_common.h"

void setUp(void)
{
}

void tearDown(void)
{
    h_teardown();
}

static void test_slave_address_range(void)
{
    TEST_ASSERT_EQUAL(H_EINVAL, h_init_only(H_RTU, 0, 9600));
    TEST_ASSERT_EQUAL(H_EINVAL, h_init_only(H_RTU, 248, 9600));
    TEST_ASSERT_EQUAL(H_EINVAL, h_init_only(H_RTU, 255, 9600));
    TEST_ASSERT_EQUAL(H_EINVAL, h_init_only(H_ASCII, 0, 9600));
    TEST_ASSERT_EQUAL(H_EINVAL, h_init_only(H_ASCII, 248, 9600));
    TEST_ASSERT_EQUAL(H_OK, h_init_only(H_RTU, 1, 9600));
    TEST_ASSERT_EQUAL(H_OK, h_init_only(H_RTU, 247, 9600));
    TEST_ASSERT_EQUAL(H_OK, h_init_only(H_ASCII, 1, 9600));
    TEST_ASSERT_EQUAL(H_OK, h_init_only(H_ASCII, 247, 9600));
}

static void test_enable_twice_is_illegal(void)
{
    h_setup(H_RTU, 1, 9600);
    TEST_ASSERT_EQUAL(H_EILLSTATE, h_enable());
}

static void test_disable_is_idempotent(void)
{
    h_setup(H_RTU, 1, 9600);
    TEST_ASSERT_EQUAL(H_OK, h_disable());
    TEST_ASSERT_EQUAL(H_OK, h_disable());
}

static void test_poll_requires_enabled_stack(void)
{
    TEST_ASSERT_EQUAL(H_OK, h_init_only(H_RTU, 1, 9600));
    TEST_ASSERT_EQUAL(H_EILLSTATE, h_poll());
    TEST_ASSERT_EQUAL(H_OK, h_enable());
    TEST_ASSERT_EQUAL(H_OK, h_poll());
    TEST_ASSERT_EQUAL(H_OK, h_disable());
    TEST_ASSERT_EQUAL(H_EILLSTATE, h_poll());
}

static void test_poll_without_event_does_nothing(void)
{
    h_setup(H_RTU, 1, 9600);
    for (int i = 0; i < 10; i++)
    {
        TEST_ASSERT_EQUAL(H_OK, h_poll());
    }
    TEST_ASSERT_EQUAL(0, h_tx_len());
}

static void test_close_requires_disabled_stack(void)
{
    h_setup(H_ASCII, 1, 9600);
    TEST_ASSERT_EQUAL(H_EILLSTATE, h_close());
    TEST_ASSERT_EQUAL(H_OK, h_disable());
    TEST_ASSERT_EQUAL(H_OK, h_close());
}

static void test_reinit_after_close(void)
{
    h_setup(H_RTU, 1, 9600);
    TEST_ASSERT_EQUAL(H_OK, h_disable());
    TEST_ASSERT_EQUAL(H_OK, h_close());
    h_setup(H_ASCII, 2, 4800);
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(4, h_transact(2, BYTES(0x03, BE(0), BE(1)), rsp, 300));
    TEST_ASSERT_EQUAL_UINT8(7, h_serial_data_bits());
}

static void test_serial_parameters_are_passed_to_port(void)
{
    TEST_ASSERT_EQUAL(H_OK, h_init_only(H_RTU, 1, 57600));
    TEST_ASSERT_EQUAL_UINT32(57600, h_serial_baud());
    TEST_ASSERT_EQUAL_UINT8(8, h_serial_data_bits());
    TEST_ASSERT_EQUAL_INT(2, h_serial_parity());
    TEST_ASSERT_EQUAL_UINT8(1, h_serial_stop_bits());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_slave_address_range);
    RUN_TEST(test_enable_twice_is_illegal);
    RUN_TEST(test_disable_is_idempotent);
    RUN_TEST(test_poll_requires_enabled_stack);
    RUN_TEST(test_poll_without_event_does_nothing);
    RUN_TEST(test_close_requires_disabled_stack);
    RUN_TEST(test_reinit_after_close);
    RUN_TEST(test_serial_parameters_are_passed_to_port);
    return UNITY_END();
}
