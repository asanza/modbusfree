/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Mode-agnostic part of the harness: request framing and response checks.
 */
#include "frames.h"
#include "harness.h"
#include "unity.h"

#include <string.h>

#define H_TCP_TID 0x1234

int h_transact(uint8_t address, const uint8_t *pdu, size_t len, uint8_t *rsp, size_t cap)
{
    uint8_t frame[700];
    uint8_t raw[300];
    size_t n;

    h_tx_clear();
    switch (h_mode())
    {
    case H_RTU:
        n = rtu_frame(address, pdu, len, frame);
        h_rx_bytes(frame, n);
        TEST_ASSERT_TRUE_MESSAGE(h_timer_fire(), "t3.5 timer not running after request");
        break;
    case H_ASCII:
        n = ascii_frame(address, pdu, len, frame);
        h_rx_bytes(frame, n);
        break;
    case H_TCP:
    default:
        n = tcp_adu(H_TCP_TID, address, pdu, len, frame);
        h_tcp_request(frame, n);
        break;
    }
    (void)h_run();

    const uint8_t *tx = h_tx_data();
    size_t txlen = h_tx_len();
    if (txlen == 0)
    {
        return -1;
    }

    size_t pdulen;
    const uint8_t *rsp_pdu;
    switch (h_mode())
    {
    case H_RTU:
        TEST_ASSERT_TRUE_MESSAGE(txlen >= 4, "RTU response too short");
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(0, ref_crc16(tx, txlen), "bad CRC in response");
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(h_slave_address(), tx[0], "bad address in response");
        rsp_pdu = &tx[1];
        pdulen = txlen - 3;
        break;
    case H_ASCII:
    {
        int r = ascii_decode(tx, txlen, raw);
        TEST_ASSERT_TRUE_MESSAGE(r >= 3, "malformed ASCII response");
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0, ref_lrc(raw, (size_t)r), "bad LRC in response");
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(h_slave_address(), raw[0], "bad address in response");
        rsp_pdu = &raw[1];
        pdulen = (size_t)r - 2;
        break;
    }
    case H_TCP:
    default:
        TEST_ASSERT_TRUE_MESSAGE(txlen >= 8, "TCP response too short");
        TEST_ASSERT_EQUAL_HEX8(H_TCP_TID >> 8, tx[0]);
        TEST_ASSERT_EQUAL_HEX8(H_TCP_TID & 0xFF, tx[1]);
        TEST_ASSERT_EQUAL_HEX8(0, tx[2]);
        TEST_ASSERT_EQUAL_HEX8(0, tx[3]);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(txlen - 6, (tx[4] << 8) | tx[5], "bad MBAP length");
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(address, tx[6], "unit id not echoed");
        rsp_pdu = &tx[7];
        pdulen = txlen - 7;
        break;
    }
    TEST_ASSERT_TRUE_MESSAGE(pdulen <= 253, "response PDU larger than 253 bytes");
    TEST_ASSERT_TRUE(pdulen <= cap);
    memcpy(rsp, rsp_pdu, pdulen);
    return (int)pdulen;
}
