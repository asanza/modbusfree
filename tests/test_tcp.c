/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Modbus TCP: MBAP header handling.
 */
#include "test_common.h"

void setUp(void)
{
    h_setup(H_TCP, H_DEFAULT_ADDRESS, 0);
}

void tearDown(void)
{
    h_teardown();
}

static void send_adu(const uint8_t *adu, size_t len)
{
    h_tx_clear();
    h_tcp_request(adu, len);
}

static void test_reference_frame(void)
{
    static const uint8_t req[] = {0xBE, 0xEF, 0x00, 0x00, 0x00, 0x06,
                                  0x11, 0x03, 0x00, 0x01, 0x00, 0x02};
    send_adu(req, sizeof(req));
    TEST_ASSERT_EQUAL(H_OK, h_run());
    static const uint8_t rsp[] = {0xBE, 0xEF, 0x00, 0x00, 0x00, 0x07, 0x11,
                                  0x03, 0x04, 0x10, 0x01, 0x10, 0x02};
    TEST_ASSERT_EQUAL(sizeof(rsp), h_tx_len());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(rsp, h_tx_data(), sizeof(rsp));
    TEST_ASSERT_EQUAL(1, h_tcp_responses());
}

static void test_exception_frame(void)
{
    static const uint8_t req[] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x02, 0xFF, 0x41};
    send_adu(req, sizeof(req));
    TEST_ASSERT_EQUAL(H_OK, h_run());
    static const uint8_t rsp[] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x03, 0xFF, 0xC1, 0x01};
    TEST_ASSERT_EQUAL(sizeof(rsp), h_tx_len());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(rsp, h_tx_data(), sizeof(rsp));
}

static void test_non_modbus_protocol_id_is_dropped(void)
{
    static const uint8_t req[] = {0x00, 0x01, 0x00, 0x01, 0x00, 0x06,
                                  0x01, 0x03, 0x00, 0x00, 0x00, 0x01};
    send_adu(req, sizeof(req));
    TEST_ASSERT_EQUAL(H_EIO, h_run());
    TEST_ASSERT_EQUAL(0, h_tcp_responses());
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_adu_without_function_code_is_dropped(void)
{
    /* 1.x computed a zero length PDU and executed whatever byte followed the
     * header in the port buffer. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    static const uint8_t req[] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x01};
    send_adu(req, sizeof(req));
    TEST_ASSERT_EQUAL(H_EIO, h_run());
    TEST_ASSERT_EQUAL(0, h_tcp_responses());
    send_adu(req, 3);
    TEST_ASSERT_EQUAL(H_EIO, h_run());
    TEST_ASSERT_EQUAL(0, h_tcp_responses());
}

static void test_mbap_length_must_match(void)
{
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    static const uint8_t req[] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x07,
                                  0x01, 0x03, 0x00, 0x00, 0x00, 0x01};
    send_adu(req, sizeof(req));
    TEST_ASSERT_EQUAL(H_EIO, h_run());
    TEST_ASSERT_EQUAL(0, h_tcp_responses());
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_maximum_pdu(void)
{
    uint8_t pdu[253] = {0x41};
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_A));
    EXPECT_RSP(pdu, sizeof(pdu), BYTES(0x41, 0xA1));
}

static void test_close_closes_port(void)
{
    TEST_ASSERT_EQUAL(H_OK, h_disable());
    TEST_ASSERT_EQUAL(H_OK, h_close());
    TEST_ASSERT_EQUAL(1, h_serial_close_calls());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_reference_frame);
    RUN_TEST(test_exception_frame);
    RUN_TEST(test_non_modbus_protocol_id_is_dropped);
    RUN_TEST(test_adu_without_function_code_is_dropped);
    RUN_TEST(test_mbap_length_must_match);
    RUN_TEST(test_maximum_pdu);
    RUN_TEST(test_close_closes_port);
    return UNITY_END();
}
