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

static void test_non_modbus_protocol_id_closes_the_connection(void)
{
    static const uint8_t req[] = {0x00, 0x01, 0x00, 0x01, 0x00, 0x06,
                                  0x01, 0x03, 0x00, 0x00, 0x00, 0x01};
    send_adu(req, sizeof(req));
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(0, h_tcp_responses());
    TEST_ASSERT_EQUAL(0, g_model.calls);
    TEST_ASSERT_EQUAL(1, h_tcp_dropped_connections());
    TEST_ASSERT_EQUAL_UINT32(1, h_stats().bus_errors);
}

static void test_adu_without_function_code_closes_the_connection(void)
{
    /* 1.x computed a zero length PDU and executed whatever byte followed the
     * header in the port buffer. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    static const uint8_t req[] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x01};
    send_adu(req, sizeof(req));
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(0, h_tcp_responses());
    TEST_ASSERT_EQUAL(1, h_tcp_dropped_connections());
}

static void test_mbap_length_frames_the_stream(void)
{
    /* The length field decides where the ADU ends: a request that is
     * longer than it says is two things, and the second is not Modbus. */
    static const uint8_t req[] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x07,
                                  0x01, 0x03, 0x00, 0x00, 0x00, 0x01};
    send_adu(req, sizeof(req));
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(0, h_tcp_responses()); /* still waiting for one byte */
    TEST_ASSERT_EQUAL(0, g_model.calls);
    static const uint8_t more[] = {0x00};
    send_adu(more, sizeof(more));
    TEST_ASSERT_EQUAL(H_OK, h_run());
    /* now 7 bytes after the header: FC03 with one extra byte */
    TEST_ASSERT_EQUAL(1, h_tcp_responses());
    TEST_ASSERT_EQUAL_HEX8(0x83, h_tx_data()[7]);
    TEST_ASSERT_EQUAL_HEX8(0x03, h_tx_data()[8]);
}

static void test_oversized_length_closes_the_connection(void)
{
    /* 254 is the largest length: unit id + 253 byte PDU. */
    uint8_t req[6 + 254] = {0x00, 0x01, 0x00, 0x00, 0x00, 254, 0x01, 0x41};
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_A));
    send_adu(req, sizeof(req));
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(1, h_tcp_responses());

    static const uint8_t big[] = {0x00, 0x02, 0x00, 0x00, 0x00, 255, 0x01, 0x41};
    send_adu(big, sizeof(big));
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(1, h_tcp_responses());
    TEST_ASSERT_EQUAL(1, h_tcp_dropped_connections());
    TEST_ASSERT_EQUAL(0, h_tcp_pending());
}

static void test_byte_by_byte_and_split_headers(void)
{
    static const uint8_t req[] = {0xBE, 0xEF, 0x00, 0x00, 0x00, 0x06,
                                  0x11, 0x03, 0x00, 0x01, 0x00, 0x02};
    for (size_t chunk = 1; chunk <= sizeof(req); chunk++)
    {
        h_tcp_chunk(chunk);
        send_adu(req, sizeof(req));
        TEST_ASSERT_EQUAL(H_OK, h_run());
        TEST_ASSERT_EQUAL(13, h_tx_len());
    }
    TEST_ASSERT_EQUAL(sizeof(req), h_tcp_responses());
}

static void test_pipelined_requests_wait_their_turn(void)
{
    /* Three requests in one segment: the stack takes one at a time and
     * leaves the rest with the port until it has answered. */
    uint8_t stream[3 * 12];
    for (int i = 0; i < 3; i++)
    {
        uint8_t req[] = {0x00, (uint8_t)i, 0x00, 0x00,       0x00, 0x06,
                         0x01, 0x03,       0x00, (uint8_t)i, 0x00, 0x01};
        memcpy(&stream[12 * i], req, sizeof(req));
    }
    h_tcp_chunk(0);
    h_tx_clear();
    h_tcp_request(stream, sizeof(stream));
    TEST_ASSERT_EQUAL(24, h_tcp_pending());
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(0, h_tcp_pending());
    TEST_ASSERT_EQUAL(3, h_tcp_responses());
    /* the last response is for the third request */
    TEST_ASSERT_EQUAL_HEX8(2, h_tx_data()[1]);
    TEST_ASSERT_EQUAL_HEX16(0x1002, (h_tx_data()[9] << 8) | h_tx_data()[10]);
}

static void reconnect(void)
{
    h_tcp_reset();
}

static void test_reset_during_execution_drops_the_response(void)
{
    static const uint8_t req[] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x06,
                                  0x01, 0x06, 0x00, 0x00, 0x12, 0x34};
    h_during_next_callback(reconnect);
    send_adu(req, sizeof(req));
    TEST_ASSERT_EQUAL(H_EIO, h_run());
    TEST_ASSERT_EQUAL(0, h_tcp_responses());
    TEST_ASSERT_EQUAL_HEX16(0x1234, g_model.holding[0]); /* it was executed */
    TEST_ASSERT_EQUAL_UINT32(1, h_stats().dropped);
    /* the new connection is served */
    send_adu(req, sizeof(req));
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(1, h_tcp_responses());
}

static void test_reset_drops_a_partial_request(void)
{
    static const uint8_t req[] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x06,
                                  0x01, 0x03, 0x00, 0x00, 0x00, 0x01};
    h_tcp_chunk(0);
    send_adu(req, 9);
    h_tcp_reset();
    send_adu(req, sizeof(req));
    TEST_ASSERT_EQUAL(H_OK, h_run());
    TEST_ASSERT_EQUAL(1, h_tcp_responses());
}

static void test_unit_id_filter(void)
{
    h_teardown();
    h_tcp_unit_id(7);
    h_setup(H_TCP, H_DEFAULT_ADDRESS, 0);
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(-1, h_transact(0xFF, BYTES(0x03, 0, 0, 0, 1), rsp, sizeof(rsp)));
    TEST_ASSERT_EQUAL_INT(-1, h_transact(0x00, BYTES(0x03, 0, 0, 0, 1), rsp, sizeof(rsp)));
    TEST_ASSERT_EQUAL(0, g_model.calls);
    TEST_ASSERT_EQUAL_INT(4, h_transact(7, BYTES(0x03, 0, 0, 0, 1), rsp, sizeof(rsp)));
    TEST_ASSERT_EQUAL_UINT32(3, h_stats().bus_messages);
    TEST_ASSERT_EQUAL_UINT32(1, h_stats().server_messages);
}

static void test_data_is_refused_while_disabled(void)
{
    static const uint8_t req[] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x06,
                                  0x01, 0x03, 0x00, 0x00, 0x00, 0x01};
    TEST_ASSERT_EQUAL(H_OK, h_disable());
    send_adu(req, sizeof(req));
    TEST_ASSERT_EQUAL(sizeof(req), h_tcp_pending());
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
    RUN_TEST(test_non_modbus_protocol_id_closes_the_connection);
    RUN_TEST(test_adu_without_function_code_closes_the_connection);
    RUN_TEST(test_mbap_length_frames_the_stream);
    RUN_TEST(test_oversized_length_closes_the_connection);
    RUN_TEST(test_byte_by_byte_and_split_headers);
    RUN_TEST(test_pipelined_requests_wait_their_turn);
    RUN_TEST(test_reset_during_execution_drops_the_response);
    RUN_TEST(test_reset_drops_a_partial_request);
    RUN_TEST(test_unit_id_filter);
    RUN_TEST(test_data_is_refused_while_disabled);
    RUN_TEST(test_maximum_pdu);
    RUN_TEST(test_close_closes_port);
    return UNITY_END();
}
