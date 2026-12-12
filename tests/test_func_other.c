/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * FC17 Report Slave ID, FC20 Read File Record, FC21 Write File Record.
 * Run over every transport.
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

/* ------------------------------- FC17 -------------------------------- */

static void test_fc17_report_slave_id(void)
{
    /* Response: fc, byte count, slave id, run indicator, additional data.
     * 1.x left out the byte count. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    TEST_ASSERT_EQUAL(H_OK, h_set_slave_id(0x42, true, BYTES('A', 'B')));
    EXPECT_RSP(BYTES(0x11), BYTES(0x11, 4, 0x42, 0xFF, 'A', 'B'));
}

static void test_fc17_run_indicator_off(void)
{
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    TEST_ASSERT_EQUAL(H_OK, h_set_slave_id(0x07, false, NULL, 0));
    EXPECT_RSP(BYTES(0x11), BYTES(0x11, 2, 0x07, 0x00));
}

#define PDU_MAX 253 /* MB_PDU_SIZE_MAX of the test build */

static void test_fc17_slave_id_limit(void)
{
    uint8_t extra[250];
    for (int i = 0; i < 250; i++)
    {
        extra[i] = (uint8_t)i;
    }
    /* The response must fit a PDU: fc, byte count, id, run indicator and
     * PDU_MAX - 4 more bytes. */
    TEST_ASSERT_EQUAL(H_ENORES, h_set_slave_id(1, true, extra, PDU_MAX - 3));
    TEST_ASSERT_EQUAL(H_OK, h_set_slave_id(1, true, extra, PDU_MAX - 4));
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(PDU_MAX, xfer(BYTES(0x11), rsp));
    TEST_ASSERT_EQUAL_HEX8(PDU_MAX - 2, rsp[1]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(extra, &rsp[4], PDU_MAX - 4);
}

static void test_fc17_maximum_slave_id(void)
{
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    uint8_t extra[30];
    for (int i = 0; i < 30; i++)
    {
        extra[i] = (uint8_t)(0x80 + i);
    }
    TEST_ASSERT_EQUAL(H_OK, h_set_slave_id(0x33, true, extra, 30));
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(2 + 32, xfer(BYTES(0x11), rsp));
    TEST_ASSERT_EQUAL_HEX8(32, rsp[1]);
    TEST_ASSERT_EQUAL_HEX8(0x33, rsp[2]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, rsp[3]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(extra, &rsp[4], 30);
}

/* ------------------------------- FC20 -------------------------------- */

#define FILE_READ(file, rec, n) 0x14, 7, 6, BE(file), BE(rec), BE(n)

static void test_fc20_read_file_record(void)
{
    EXPECT_RSP(BYTES(FILE_READ(1, 2, 3)), BYTES(0x14, 8, 7, 6, BE(0x1002), BE(0x1003), BE(0x1004)));
    TEST_ASSERT_EQUAL(M_CALL_FILE, g_model.last.kind);
    TEST_ASSERT_EQUAL_UINT16(1, g_model.last.file);
    TEST_ASSERT_EQUAL_UINT16(2, g_model.last.address);
    TEST_ASSERT_EQUAL_UINT16(3, g_model.last.count);
    TEST_ASSERT_EQUAL(0, g_model.last.write);
}

static void test_fc20_read_123_records_is_the_maximum(void)
{
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(4 + 246, xfer(BYTES(FILE_READ(3, 0, 123)), rsp));
    TEST_ASSERT_EQUAL_HEX8(248, rsp[1]);
    TEST_ASSERT_EQUAL_HEX8(247, rsp[2]);
    TEST_ASSERT_EQUAL_HEX8(0x30, rsp[4 + 2 * 122]);
    TEST_ASSERT_EQUAL_HEX8(122, rsp[5 + 2 * 122]);
    EXPECT_EXCEPTION(BYTES(FILE_READ(3, 0, 124)), EX_ILLEGAL_DATA_VALUE);
}

static void test_fc20_byte_count_must_be_7(void)
{
    EXPECT_EXCEPTION(BYTES(0x14, 6, 6, BE(1), BE(2), BE(3)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x14, 8, 6, BE(1), BE(2), BE(3)), EX_ILLEGAL_DATA_VALUE);
}

static void test_fc20_several_sub_requests(void)
{
    EXPECT_RSP(
        BYTES(0x14, 21, 6, BE(1), BE(2), BE(2), 6, BE(3), BE(9), BE(1), 6, BE(2), BE(0), BE(1)),
        BYTES(0x14, 14, 5, 6, BE(0x1002), BE(0x1003), 3, 6, BE(0x3009), 3, 6, BE(0x2000)));
    TEST_ASSERT_EQUAL(3, g_model.calls);
    EXPECT_EXCEPTION(BYTES(0x14, 7, 6, BE(1), BE(2)), EX_ILLEGAL_DATA_VALUE);
}

static void test_fc20_response_must_fit(void)
{
    /* Two sub-requests of 123 records: each fits alone, not together. */
    EXPECT_EXCEPTION(BYTES(0x14, 14, 6, BE(1), BE(0), BE(123), 6, BE(2), BE(0), BE(123)),
                     EX_ILLEGAL_DATA_VALUE);
    /* 2 + (2 + 2 * 60) + (2 + 2 * 64) = 254 */
    EXPECT_EXCEPTION(BYTES(0x14, 14, 6, BE(1), BE(0), BE(60), 6, BE(2), BE(0), BE(64)),
                     EX_ILLEGAL_DATA_VALUE);
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(
        252, xfer(BYTES(0x14, 14, 6, BE(1), BE(0), BE(60), 6, BE(2), BE(0), BE(63)), rsp));
    TEST_ASSERT_EQUAL(2, g_model.calls);
}

static void test_fc20_file_and_record_ranges(void)
{
    /* Files are 1..65535, records 0..9999: checked before the callback. */
    EXPECT_EXCEPTION(BYTES(FILE_READ(0, 0, 1)), EX_ILLEGAL_DATA_ADDRESS);
    EXPECT_EXCEPTION(BYTES(FILE_READ(1, 10000, 1)), EX_ILLEGAL_DATA_ADDRESS);
    EXPECT_EXCEPTION(BYTES(FILE_READ(1, 9999, 2)), EX_ILLEGAL_DATA_ADDRESS);
    EXPECT_EXCEPTION(BYTES(FILE_READ(1, 0, 0)), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
    /* one bad sub-request stops all of them */
    EXPECT_EXCEPTION(BYTES(0x14, 14, 6, BE(1), BE(0), BE(1), 6, BE(0), BE(0), BE(1)),
                     EX_ILLEGAL_DATA_ADDRESS);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc20_unknown_file_gives_illegal_address(void)
{
    EXPECT_EXCEPTION(BYTES(FILE_READ(9, 0, 1)), EX_ILLEGAL_DATA_ADDRESS);
    EXPECT_EXCEPTION(BYTES(FILE_READ(0, 199, 2)), EX_ILLEGAL_DATA_ADDRESS);
}

static void test_fc20_callback_failure(void)
{
    g_model.fail_kind = M_CALL_FILE;
    g_model.fail_code = H_EIO;
    EXPECT_EXCEPTION(BYTES(FILE_READ(1, 0, 1)), EX_SLAVE_DEVICE_FAILURE);
}

static void test_fc20_record_length_overflow_is_rejected(void)
{
    /* 1.x computed 0x8000 * 2 in 16 bits (= 0), passed the size check and
     * asked the callback for 32768 records: a buffer overflow. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    EXPECT_EXCEPTION(BYTES(FILE_READ(0, 0, 0x8000)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(FILE_READ(0, 0, 0x8001)), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc20_reference_type_must_be_6(void)
{
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    EXPECT_EXCEPTION(BYTES(0x14, 7, 5, BE(1), BE(2), BE(3)), EX_ILLEGAL_DATA_ADDRESS);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

/* ------------------------------- FC21 -------------------------------- */

static void test_fc21_write_file_record_echoes_request(void)
{
    EXPECT_RSP(BYTES(0x15, 11, 6, BE(2), BE(5), BE(2), BE(0xAAAA), BE(0xBBBB)),
               BYTES(0x15, 11, 6, BE(2), BE(5), BE(2), BE(0xAAAA), BE(0xBBBB)));
    TEST_ASSERT_EQUAL_HEX16(0x2004, g_model.files[2][4]);
    TEST_ASSERT_EQUAL_HEX16(0xAAAA, g_model.files[2][5]);
    TEST_ASSERT_EQUAL_HEX16(0xBBBB, g_model.files[2][6]);
    TEST_ASSERT_EQUAL_HEX16(0x2007, g_model.files[2][7]);
    TEST_ASSERT_EQUAL_UINT16(2, g_model.last.file);
    TEST_ASSERT_EQUAL_UINT16(5, g_model.last.address);
    TEST_ASSERT_EQUAL_UINT16(2, g_model.last.count);
    TEST_ASSERT_EQUAL(1, g_model.last.write);
}

static void test_fc21_write_122_records(void)
{
    uint8_t req[260] = {0x15, 7 + 244, 6, BE(1), BE(0), BE(122)};
    for (int i = 0; i < 244; i++)
    {
        req[9 + i] = (uint8_t)i;
    }
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(9 + 244, xfer(req, 9 + 244, rsp));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(req, rsp, 9 + 244);
    TEST_ASSERT_EQUAL_HEX16(0xF2F3, g_model.files[1][121]);
}

static void test_fc21_byte_count_must_match_record_length(void)
{
    EXPECT_EXCEPTION(BYTES(0x15, 10, 6, BE(2), BE(5), BE(2), BE(0xAAAA), BE(0xBBBB)),
                     EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x15, 9, 6, BE(2), BE(5), BE(2), BE(0xAAAA), BE(0xBBBB)),
                     EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc21_too_short_is_rejected(void)
{
    EXPECT_EXCEPTION(BYTES(0x15, 7, 6, BE(2), BE(5)), EX_ILLEGAL_DATA_VALUE);
    EXPECT_EXCEPTION(BYTES(0x15), EX_ILLEGAL_DATA_VALUE);
}

static void test_fc21_unknown_file_gives_illegal_address(void)
{
    EXPECT_EXCEPTION(BYTES(0x15, 9, 6, BE(4), BE(0), BE(1), BE(1)), EX_ILLEGAL_DATA_ADDRESS);
}

static void test_fc21_data_must_match_frame_length(void)
{
    /* 1.x wrote stale buffer content past the end of the request. */
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    EXPECT_EXCEPTION(BYTES(0x15, 11, 6, BE(2), BE(5), BE(2), BE(0xAAAA)), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc21_record_length_overflow_is_rejected(void)
{
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    EXPECT_EXCEPTION(BYTES(0x15, 7, 6, BE(0), BE(0), BE(0x8000)), EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

static void test_fc21_several_sub_requests(void)
{
    EXPECT_RSP(BYTES(0x15, 20, 6, BE(1), BE(3), BE(1), BE(0x1111), 6, BE(2), BE(7), BE(2),
                     BE(0x2222), BE(0x3333)),
               BYTES(0x15, 20, 6, BE(1), BE(3), BE(1), BE(0x1111), 6, BE(2), BE(7), BE(2),
                     BE(0x2222), BE(0x3333)));
    TEST_ASSERT_EQUAL_HEX16(0x1111, g_model.files[1][3]);
    TEST_ASSERT_EQUAL_HEX16(0x2222, g_model.files[2][7]);
    TEST_ASSERT_EQUAL_HEX16(0x3333, g_model.files[2][8]);
    TEST_ASSERT_EQUAL(2, g_model.calls);
}

static void test_fc21_nothing_is_written_if_a_sub_request_is_bad(void)
{
    /* second sub-request names file 0 */
    EXPECT_EXCEPTION(
        BYTES(0x15, 18, 6, BE(1), BE(3), BE(1), BE(0x1111), 6, BE(0), BE(7), BE(1), BE(0x2222)),
        EX_ILLEGAL_DATA_ADDRESS);
    /* second sub-request is cut short */
    EXPECT_EXCEPTION(BYTES(0x15, 16, 6, BE(1), BE(3), BE(1), BE(0x1111), 6, BE(2), BE(7), BE(1)),
                     EX_ILLEGAL_DATA_VALUE);
    /* trailing byte after the last sub-request */
    EXPECT_EXCEPTION(BYTES(0x15, 10, 6, BE(1), BE(3), BE(1), BE(0x1111), 0x00),
                     EX_ILLEGAL_DATA_VALUE);
    TEST_ASSERT_EQUAL(0, g_model.calls);
    TEST_ASSERT_EQUAL_HEX16(0x1003, g_model.files[1][3]);
}

static void test_fc21_reference_type_must_be_6(void)
{
    /* Behaviour change: this was a bug in FreeModbus 1.x. */
    EXPECT_EXCEPTION(BYTES(0x15, 9, 0, BE(2), BE(5), BE(1), BE(0xAAAA)), EX_ILLEGAL_DATA_ADDRESS);
    TEST_ASSERT_EQUAL(0, g_model.calls);
}

int main(void)
{
    UNITY_BEGIN();
    FOR_EACH_MODE({
        RUN_TEST(test_fc17_report_slave_id);
        RUN_TEST(test_fc17_run_indicator_off);
        RUN_TEST(test_fc17_slave_id_limit);
        RUN_TEST(test_fc17_maximum_slave_id);
        RUN_TEST(test_fc20_read_file_record);
        RUN_TEST(test_fc20_read_123_records_is_the_maximum);
        RUN_TEST(test_fc20_byte_count_must_be_7);
        RUN_TEST(test_fc20_several_sub_requests);
        RUN_TEST(test_fc20_response_must_fit);
        RUN_TEST(test_fc20_file_and_record_ranges);
        RUN_TEST(test_fc20_unknown_file_gives_illegal_address);
        RUN_TEST(test_fc20_callback_failure);
        RUN_TEST(test_fc20_record_length_overflow_is_rejected);
        RUN_TEST(test_fc20_reference_type_must_be_6);
        RUN_TEST(test_fc21_write_file_record_echoes_request);
        RUN_TEST(test_fc21_write_122_records);
        RUN_TEST(test_fc21_byte_count_must_match_record_length);
        RUN_TEST(test_fc21_too_short_is_rejected);
        RUN_TEST(test_fc21_unknown_file_gives_illegal_address);
        RUN_TEST(test_fc21_data_must_match_frame_length);
        RUN_TEST(test_fc21_record_length_overflow_is_rejected);
        RUN_TEST(test_fc21_several_sub_requests);
        RUN_TEST(test_fc21_nothing_is_written_if_a_sub_request_is_bad);
        RUN_TEST(test_fc21_reference_type_must_be_6);
    });
    return UNITY_END();
}
