/*
 * modbusfree: Modbus RTU/ASCII/TCP server stack for embedded systems.
 *
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * A build with MB_PDU_SIZE_MAX 32, one custom handler slot
 * (MB_FUNC_HANDLERS_MAX 1) and 5 byte ASCII transmit blocks
 * (MB_SER_TX_CHUNK 5): reads whose response would not fit, and requests too
 * long for the frame buffer, are answered with exception 03 without
 * executing anything.
 */
#include "test_common.h"

h_mode_t g_test_mode;

#define PDU_MAX 32 /* MB_PDU_SIZE_MAX of this build */
#define OTHER_ADDRESS (H_DEFAULT_ADDRESS + 1)

void setUp(void)
{
    h_setup(g_test_mode, H_DEFAULT_ADDRESS, H_DEFAULT_BAUD);
}

void tearDown(void)
{
    h_teardown();
}

/* FC16 writing `count` registers from address 0, values 0xC000 + i. */
static size_t write_regs(uint16_t count, uint8_t *pdu)
{
    size_t n = 0;
    pdu[n++] = 0x10;
    pdu[n++] = 0;
    pdu[n++] = 0;
    pdu[n++] = (uint8_t)(count >> 8);
    pdu[n++] = (uint8_t)count;
    pdu[n++] = (uint8_t)(2 * count);
    for (uint16_t i = 0; i < count; i++)
    {
        pdu[n++] = 0xC0;
        pdu[n++] = (uint8_t)i;
    }
    return n;
}

/* ------------------------------- reads -------------------------------- */

static void test_register_reads_are_limited_by_the_pdu(void)
{
    /* fc, byte count and 15 registers: 32 bytes */
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(PDU_MAX, xfer(BYTES(0x03, BE(0), BE(15)), rsp));
    TEST_ASSERT_EQUAL_INT(PDU_MAX, xfer(BYTES(0x04, BE(0), BE(15)), rsp));
    TEST_ASSERT_EQUAL(2, g_model.calls);
    EXPECT_EXCEPTION(BYTES(0x03, BE(0), BE(16)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x04, BE(0), BE(16)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x17, BE(0), BE(16), BE(0), BE(1), 2, BE(7)), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(2, g_model.calls);
    TEST_ASSERT_EQUAL_HEX16(0x1000, g_model.holding[0]); /* FC23 wrote nothing */
}

static void test_bit_reads_are_limited_by_the_pdu(void)
{
    /* fc, byte count and 30 bytes of 8 bits */
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(PDU_MAX, xfer(BYTES(0x01, BE(0), BE(240)), rsp));
    TEST_ASSERT_EQUAL_INT(PDU_MAX, xfer(BYTES(0x02, BE(0), BE(240)), rsp));
    EXPECT_EXCEPTION(BYTES(0x01, BE(0), BE(241)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x02, BE(0), BE(241)), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(2, g_model.calls);
}

/* ------------------------------- writes ------------------------------- */

static void test_write_that_fits_is_executed(void)
{
    uint8_t pdu[64];
    size_t n = write_regs(13, pdu); /* 6 + 26 = 32 bytes */
    TEST_ASSERT_EQUAL(PDU_MAX, n);
    EXPECT_RSP(pdu, n, BYTES(0x10, BE(0), BE(13)));
    TEST_ASSERT_EQUAL_HEX16(0xC00C, g_model.holding[12]);
}

static void test_write_too_long_is_answered_without_executing(void)
{
    uint8_t pdu[64];
    size_t n = write_regs(14, pdu); /* 34 bytes */
    EXPECT_EXCEPTION(pdu, n, EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
    TEST_ASSERT_EQUAL_HEX16(0x1000, g_model.holding[0]);
    h_stats_t s = h_stats();
    TEST_ASSERT_EQUAL_UINT32(1, s.overruns);
    TEST_ASSERT_EQUAL_UINT32(1, s.exceptions);
    TEST_ASSERT_EQUAL_UINT32(1, s.server_messages);
    TEST_ASSERT_EQUAL_UINT32(0, s.bus_errors);
    TEST_ASSERT_EQUAL_UINT32(0, s.busy);
    TEST_ASSERT_EQUAL_UINT(0, h_tcp_dropped_connections());

    /* and the line works afterwards */
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 2, BE(0x1000)));
}

static void test_longest_modbus_request_is_answered(void)
{
    uint8_t pdu[300];
    size_t n = write_regs(123, pdu); /* 252 bytes */
    EXPECT_EXCEPTION(pdu, n, EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_too_long_for_another_slave_is_ignored(void)
{
    SERIAL_ONLY();
    uint8_t pdu[64], rsp[300];
    size_t n = write_regs(14, pdu);
    TEST_ASSERT_EQUAL_INT(-1, h_transact(OTHER_ADDRESS, pdu, n, rsp, sizeof(rsp)));
    TEST_ASSERT_EQUAL_UINT32(1, h_stats().bus_messages);
    TEST_ASSERT_EQUAL_UINT32(0, h_stats().server_messages);
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 2, BE(0x1000)));
}

static void test_too_long_broadcast_is_not_executed(void)
{
    SERIAL_ONLY();
    uint8_t pdu[64], rsp[300];
    size_t n = write_regs(14, pdu);
    TEST_ASSERT_EQUAL_INT(-1, h_transact(0, pdu, n, rsp, sizeof(rsp)));
    TEST_ASSERT_EQUAL(0, g_model.calls);
    TEST_ASSERT_EQUAL_UINT32(1, h_stats().no_responses);
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 2, BE(0x1000)));
}

static void test_too_long_with_a_bad_checksum_is_dropped(void)
{
    SERIAL_ONLY();
    uint8_t pdu[64], f[200];
    size_t n = write_regs(14, pdu);
    size_t len;
    if (h_mode() == H_RTU)
    {
        len = rtu_frame(H_DEFAULT_ADDRESS, pdu, n, f);
        f[len - 1] ^= 0x01; /* CRC */
    }
    else
    {
        len = ascii_frame(H_DEFAULT_ADDRESS, pdu, n, f);
        f[len - 3] = f[len - 3] == '0' ? '1' : '0'; /* LRC */
    }
    h_rx_bytes(f, len);
    (void)h_timer_fire();
    (void)h_run();
    TEST_ASSERT_EQUAL(0, h_tx_len());
    TEST_ASSERT_EQUAL(0, g_model.calls);
    TEST_ASSERT_EQUAL_UINT32(1, h_stats().bus_errors);
    TEST_ASSERT_EQUAL_UINT32(1, h_stats().overruns);
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 2, BE(0x1000)));
}

static void test_longer_than_modbus_is_one_overrun(void)
{
    SERIAL_ONLY();
    uint8_t pdu[300], f[700];
    memset(pdu, 0x10, sizeof(pdu));
    size_t len = h_mode() == H_RTU ? rtu_frame(H_DEFAULT_ADDRESS, pdu, 280, f)
                                   : ascii_frame(H_DEFAULT_ADDRESS, pdu, 280, f);
    h_rx_bytes(f, len);
    (void)h_timer_fire();
    (void)h_run();
    TEST_ASSERT_EQUAL(0, h_tx_len());
    TEST_ASSERT_EQUAL(0, g_model.calls);
    TEST_ASSERT_EQUAL_UINT32(1, h_stats().overruns);
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 2, BE(0x1000)));
}

/* ------------------------------ FC17 --------------------------------- */

static void test_slave_id_is_limited_by_the_pdu(void)
{
    uint8_t extra[40] = {0};
    TEST_ASSERT_EQUAL(H_ENORES, h_set_slave_id(1, true, extra, PDU_MAX - 3));
    TEST_ASSERT_EQUAL(H_OK, h_set_slave_id(1, true, extra, PDU_MAX - 4));
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(PDU_MAX, xfer(BYTES(0x11), rsp));
}

/* ----------------------------- handlers ------------------------------- */

static void test_one_custom_handler_slot(void)
{
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_A));
    TEST_ASSERT_EQUAL(H_ENORES, h_register_handler(0x42, H_HANDLER_B));
    TEST_ASSERT_EQUAL(H_ENORES, h_register_handler(0x03, H_HANDLER_B));

    /* Built-in handlers can be removed and restored without a slot. */
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x03, H_HANDLER_NONE));
    EXPECT_EXCEPTION(BYTES(0x03, BE(0), BE(1)), EX_ILLEGAL_FUNCTION);
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x03, H_HANDLER_DEFAULT));
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 2, BE(0x1000)));

    /* Freeing the slot lets a built-in be replaced. */
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x41, H_HANDLER_NONE));
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x03, H_HANDLER_B));
    TEST_ASSERT_EQUAL_INT(2, xfer(BYTES(0x03, BE(0), BE(1)), rsp));
    TEST_ASSERT_EQUAL_HEX8(0xB2, rsp[1]);

    /* Restoring the built-in frees the slot again. */
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x03, H_HANDLER_DEFAULT));
    EXPECT_RSP(BYTES(0x03, BE(0), BE(1)), BYTES(0x03, 2, BE(0x1000)));
    TEST_ASSERT_EQUAL(H_OK, h_register_handler(0x42, H_HANDLER_A));
    TEST_ASSERT_EQUAL_INT(2, xfer(BYTES(0x42), rsp));
    TEST_ASSERT_EQUAL_HEX8(0xA1, rsp[1]);
}

int main(void)
{
    UNITY_BEGIN();
    FOR_EACH_MODE({
        RUN_TEST(test_register_reads_are_limited_by_the_pdu);
        RUN_TEST(test_bit_reads_are_limited_by_the_pdu);
        RUN_TEST(test_write_that_fits_is_executed);
        RUN_TEST(test_write_too_long_is_answered_without_executing);
        RUN_TEST(test_longest_modbus_request_is_answered);
        RUN_TEST(test_too_long_for_another_slave_is_ignored);
        RUN_TEST(test_too_long_broadcast_is_not_executed);
        RUN_TEST(test_too_long_with_a_bad_checksum_is_dropped);
        RUN_TEST(test_longer_than_modbus_is_one_overrun);
        RUN_TEST(test_slave_id_is_limited_by_the_pdu);
        RUN_TEST(test_one_custom_handler_slot);
    });
    return UNITY_END();
}
