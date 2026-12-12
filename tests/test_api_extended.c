/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * API details: configuration checks, port failures, optional callbacks,
 * handler table management and the instance state machine.
 */
#include "fake_port.h"
#include "frames.h"
#include "model.h"
#include "unity.h"

#include "modbusfree.h"

#include <string.h>

#ifdef H_PORT_EVENTS
#define USE_PORT_EVENTS true
#else
#define USE_PORT_EVENTS false
#endif

static mb_t mb;
static fake_port_t port;
static model_t model;
static mb_port_ops_t ops; /* modifiable copy */
static mb_config_t cfg;

static mb_err_t cb_holding(void *user, const mb_request_t *req, uint8_t *buf)
{
    return (mb_err_t)model_holding(user, buf, req->address, req->count, req->mode == MB_REG_WRITE);
}

static const mb_callbacks_t holding_only = {.holding = cb_holding};

void setUp(void)
{
    model_reset(&model);
    fake_reset(&port, &mb, USE_PORT_EVENTS);
    ops = *fake_ops_for(&port);
    memset(&cfg, 0, sizeof(cfg));
    cfg.mode = MB_MODE_RTU;
    cfg.port = &ops;
    cfg.port_ctx = &port;
    cfg.callbacks = &holding_only;
    cfg.user = &model;
    cfg.slave_address = 1;
    cfg.baud_rate = 19200;
    cfg.parity = MB_PAR_EVEN;
    memset(&mb, 0, sizeof(mb));
}

void tearDown(void)
{
    (void)mb_disable(&mb);
    (void)mb_close(&mb);
}

static void start(void)
{
    TEST_ASSERT_EQUAL(MB_OK, mb_init(&mb, &cfg));
    TEST_ASSERT_EQUAL(MB_OK, mb_enable(&mb));
    if (cfg.mode == MB_MODE_RTU)
    {
        TEST_ASSERT_TRUE(fake_timer_fire(&port));
    }
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
}

/* RTU request/response on the configured address. Returns the PDU length. */
static int rtu_xfer(uint8_t address, const uint8_t *pdu, size_t len, uint8_t *rsp)
{
    uint8_t frame[300];
    size_t n = rtu_frame(address, pdu, len, frame);
    port.txlen = 0;
    fake_rx(&port, frame, n);
    TEST_ASSERT_TRUE(fake_timer_fire(&port));
    (void)fake_run(&port);
    if (port.txlen == 0)
    {
        return -1;
    }
    TEST_ASSERT_EQUAL_HEX16(0, ref_crc16(port.tx, port.txlen));
    memcpy(rsp, &port.tx[1], port.txlen - 3);
    return (int)port.txlen - 3;
}

/* -------------------------- configuration ---------------------------- */

static void test_null_arguments(void)
{
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(NULL, &cfg));
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, NULL));
    cfg.port = NULL;
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_enable(NULL));
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_disable(NULL));
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_close(NULL));
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_poll(NULL));
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_register_handler(NULL, 0x41, NULL));
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_set_slave_id(NULL, 1, true, NULL, 0));
}

static void test_serial_parameters_are_checked(void)
{
    mb_config_t good = cfg;

    cfg.baud_rate = 0;
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
    cfg = good;
    cfg.parity = (mb_parity_t)3;
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
    cfg = good;
    cfg.stop_bits = 3;
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
    cfg = good;
    cfg.mode = (mb_mode_t)7;
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
    cfg = good;
    cfg.baud_rate = 11; /* t3.5 does not fit in 16 bits of 50us ticks */
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
    cfg.baud_rate = 12;
    TEST_ASSERT_EQUAL(MB_OK, mb_init(&mb, &cfg));
    TEST_ASSERT_EQUAL_UINT16(64166, port.timeout_50us);
    /* rejected configurations never reached the port */
    TEST_ASSERT_EQUAL_UINT(1, port.serial_init_calls);
}

static void test_stop_bits_default_to_one(void)
{
    cfg.stop_bits = 0;
    TEST_ASSERT_EQUAL(MB_OK, mb_init(&mb, &cfg));
    TEST_ASSERT_EQUAL_UINT8(1, port.stop_bits);
    cfg.stop_bits = 2;
    cfg.mode = MB_MODE_ASCII;
    TEST_ASSERT_EQUAL(MB_OK, mb_init(&mb, &cfg));
    TEST_ASSERT_EQUAL_UINT8(2, port.stop_bits);
}

static void test_required_port_functions(void)
{
    /* Each of these is required for serial modes. */
    size_t offsets[] = {
        offsetof(mb_port_ops_t, serial_init),   offsetof(mb_port_ops_t, serial_enable),
        offsetof(mb_port_ops_t, timer_init),    offsetof(mb_port_ops_t, timer_enable),
        offsetof(mb_port_ops_t, timer_disable),
    };
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++)
    {
        ops = *fake_ops_for(&port);
        memset((char *)&ops + offsets[i], 0, sizeof(void (*)(void)));
        TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
        TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_enable(&mb));
    }
    /* ...but TCP does not need them */
    cfg.mode = MB_MODE_TCP;
    TEST_ASSERT_EQUAL(MB_OK, mb_init(&mb, &cfg));
    (void)mb_close(&mb);

    size_t tcp_offsets[] = {
        offsetof(mb_port_ops_t, tcp_init),
        offsetof(mb_port_ops_t, tcp_send),
    };
    for (size_t i = 0; i < sizeof(tcp_offsets) / sizeof(tcp_offsets[0]); i++)
    {
        ops = *fake_ops_for(&port);
        memset((char *)&ops + tcp_offsets[i], 0, sizeof(void (*)(void)));
        TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
    }
}

static void test_serial_io_functions_are_required(void)
{
#if MB_SER_BUFFERED_IO
    ops.serial_send = NULL;
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
#else
    ops.serial_get_byte = NULL;
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
    ops = *fake_ops_for(&port);
    ops.serial_put_byte = NULL;
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
#endif
    /* TCP does not need them */
    cfg.mode = MB_MODE_TCP;
    TEST_ASSERT_EQUAL(MB_OK, mb_init(&mb, &cfg));
}

static void test_optional_port_functions(void)
{
    ops.serial_close = NULL;
    ops.timer_close = NULL;
    ops.delay_ms = NULL;
    start();
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(4, rtu_xfer(1, (const uint8_t[]){0x03, 0, 0, 0, 1}, 5, rsp));
    TEST_ASSERT_EQUAL(MB_OK, mb_disable(&mb));
    TEST_ASSERT_EQUAL(MB_OK, mb_close(&mb));
}

static void test_critical_section_functions_are_required(void)
{
    for (int mode = MB_MODE_RTU; mode <= MB_MODE_TCP; mode++)
    {
        cfg.mode = (mb_mode_t)mode;
        ops = *fake_ops_for(&port);
        ops.enter_critical = NULL;
        TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
        ops = *fake_ops_for(&port);
        ops.exit_critical = NULL;
        TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
        ops = *fake_ops_for(&port);
        TEST_ASSERT_EQUAL(MB_OK, mb_init(&mb, &cfg));
        TEST_ASSERT_EQUAL(MB_OK, mb_close(&mb));
    }
}

static void test_event_functions_come_in_pairs(void)
{
    ops = fake_ops_events;
    ops.event_get = NULL;
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
    ops = fake_ops_events;
    ops.event_post = NULL;
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
}

static void test_tx_delay_requires_delay_function(void)
{
    cfg.tx_delay_ms = 5;
    ops.delay_ms = NULL;
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_init(&mb, &cfg));
}

/* ---------------------------- port failures ---------------------------- */

static void test_serial_init_failure(void)
{
    port.fail_serial_init = true;
    TEST_ASSERT_EQUAL(MB_EPORTERR, mb_init(&mb, &cfg));
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_enable(&mb));
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_poll(&mb));
    port.fail_serial_init = false;
    port.fail_timer_init = true;
    cfg.mode = MB_MODE_ASCII;
    TEST_ASSERT_EQUAL(MB_EPORTERR, mb_init(&mb, &cfg));
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_enable(&mb));
}

static void test_tcp_init_failure_leaves_instance_unusable(void)
{
    /* 1.x left the stack "disabled" with NULL function pointers, so a
     * following eMBEnable() crashed. */
    cfg.mode = MB_MODE_TCP;
    port.fail_tcp_init = true;
    TEST_ASSERT_EQUAL(MB_EPORTERR, mb_init(&mb, &cfg));
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_enable(&mb));
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_close(&mb));
}

static void test_tcp_port_number(void)
{
    cfg.mode = MB_MODE_TCP;
    TEST_ASSERT_EQUAL(MB_OK, mb_init(&mb, &cfg));
    TEST_ASSERT_EQUAL_UINT16(502, port.tcp_port);
    cfg.tcp_port = 1502;
    TEST_ASSERT_EQUAL(MB_OK, mb_init(&mb, &cfg));
    TEST_ASSERT_EQUAL_UINT16(1502, port.tcp_port);
}

static void test_tcp_send_failure_is_reported(void)
{
    cfg.mode = MB_MODE_TCP;
    start();
    uint8_t adu[32];
    size_t n = tcp_adu(1, 1, (const uint8_t[]){0x03, 0, 0, 0, 1}, 5, adu);
    port.fail_tcp_send = true;
    fake_tcp_request(&port, adu, n);
    TEST_ASSERT_EQUAL(MB_EIO, fake_run(&port));
}

static void test_tcp_disable_and_close(void)
{
    cfg.mode = MB_MODE_TCP;
    start();
    TEST_ASSERT_EQUAL(MB_OK, mb_disable(&mb));
    TEST_ASSERT_EQUAL_UINT(1, port.tcp_disable_calls);
    TEST_ASSERT_EQUAL(MB_OK, mb_close(&mb));
    TEST_ASSERT_EQUAL_UINT(1, port.tcp_close_calls);
}

/* ------------------------------ life cycle ------------------------------ */

static void test_zeroed_instance_is_not_initialised(void)
{
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_enable(&mb));
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_disable(&mb));
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_close(&mb));
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_poll(&mb));
    /* an early interrupt must not crash */
#if MB_SER_BUFFERED_IO
    TEST_ASSERT_FALSE(mb_port_on_rx_bytes(&mb, (const uint8_t *)"x", 1));
    TEST_ASSERT_FALSE(mb_port_on_rx_frame(&mb, (const uint8_t *)"x", 1));
    TEST_ASSERT_FALSE(mb_port_on_tx_done(&mb));
#else
    TEST_ASSERT_FALSE(mb_port_on_rx(&mb));
    TEST_ASSERT_FALSE(mb_port_on_tx_empty(&mb));
#endif
    TEST_ASSERT_FALSE(mb_port_on_timer(&mb));
    TEST_ASSERT_FALSE(mb_port_post_event(&mb, MB_EV_READY));
}

static void test_close_releases_serial_and_timer(void)
{
    start();
    TEST_ASSERT_EQUAL(MB_OK, mb_disable(&mb));
    TEST_ASSERT_EQUAL(MB_OK, mb_close(&mb));
    TEST_ASSERT_EQUAL_UINT(1, port.serial_close_calls);
    TEST_ASSERT_EQUAL_UINT(1, port.timer_close_calls);
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_enable(&mb));
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_close(&mb));
    /* can be initialised again */
    start();
}

static void test_disable_during_transmission(void)
{
    start();
    uint8_t frame[32];
    size_t n = rtu_frame(1, (const uint8_t[]){0x03, 0, 0, 0, 10}, 5, frame);
    fake_rx(&port, frame, n);
    TEST_ASSERT_TRUE(fake_timer_fire(&port));
    (void)mb_poll(&mb);
#if !MB_SER_BUFFERED_IO
    (void)mb_port_on_tx_empty(&mb);
    (void)mb_port_on_tx_empty(&mb);
#endif
    TEST_ASSERT_TRUE(port.tx_en);
    TEST_ASSERT_EQUAL(MB_OK, mb_disable(&mb));
    TEST_ASSERT_FALSE(port.tx_en);
    TEST_ASSERT_FALSE(port.rx_en);

    /* After re-enabling, the stack starts cleanly. */
    port.ev_pending = false;
    TEST_ASSERT_EQUAL(MB_OK, mb_enable(&mb));
    TEST_ASSERT_TRUE(fake_timer_fire(&port));
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(4, rtu_xfer(1, (const uint8_t[]){0x03, 0, 0, 0, 1}, 5, rsp));
}

static void test_event_pending(void)
{
    start();
    if (USE_PORT_EVENTS)
    {
        TEST_ASSERT_TRUE(mb_event_pending(&mb)); /* unknown: always poll */
        return;
    }
    TEST_ASSERT_FALSE(mb_event_pending(&mb));
    uint8_t frame[32];
    size_t n = rtu_frame(1, (const uint8_t[]){0x03, 0, 0, 0, 1}, 5, frame);
    fake_rx(&port, frame, n);
    TEST_ASSERT_FALSE(mb_event_pending(&mb));
    TEST_ASSERT_TRUE(fake_timer_fire(&port));
    TEST_ASSERT_TRUE(mb_event_pending(&mb));
    (void)mb_poll(&mb);
    TEST_ASSERT_FALSE(mb_event_pending(&mb)); /* executed, transmitting */
}

static void test_critical_sections_are_used(void)
{
    start();
    TEST_ASSERT_TRUE(port.critical_sections > 0);
}

/* ------------------------------ behaviour ------------------------------- */

static void test_tx_delay(void)
{
    cfg.tx_delay_ms = 7;
    start();
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(4, rtu_xfer(1, (const uint8_t[]){0x03, 0, 0, 0, 1}, 5, rsp));
    TEST_ASSERT_EQUAL_UINT(1, port.delay_calls);
    TEST_ASSERT_EQUAL_UINT16(7, port.last_delay_ms);
    /* no delay for broadcasts (nothing is sent) */
    TEST_ASSERT_EQUAL_INT(-1, rtu_xfer(0, (const uint8_t[]){0x06, 0, 0, 0, 1}, 5, rsp));
    TEST_ASSERT_EQUAL_UINT(1, port.delay_calls);
}

static void test_tx_delay_in_ascii_and_rtu(void)
{
    /* 1.x applied the RTU delay only when ASCII support was compiled out. */
    cfg.tx_delay_ms = 3;
    cfg.mode = MB_MODE_ASCII;
    start();
    uint8_t frame[64];
    size_t n = ascii_frame(1, (const uint8_t[]){0x03, 0, 0, 0, 1}, 5, frame);
    fake_rx(&port, frame, n);
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port));
    TEST_ASSERT_EQUAL_UINT(1, port.delay_calls);
}

static void test_missing_callbacks_give_illegal_function(void)
{
    cfg.callbacks = NULL;
    start();
    static const uint8_t requests[][6] = {
        {0x01, 0, 0, 0, 1}, {0x02, 0, 0, 0, 1},    {0x03, 0, 0, 0, 1},
        {0x04, 0, 0, 0, 1}, {0x05, 0, 0, 0xFF, 0}, {0x06, 0, 0, 0, 1},
    };
    uint8_t rsp[300];
    for (size_t i = 0; i < sizeof(requests) / sizeof(requests[0]); i++)
    {
        TEST_ASSERT_EQUAL_INT(2, rtu_xfer(1, requests[i], 5, rsp));
        TEST_ASSERT_EQUAL_HEX8(requests[i][0] | 0x80, rsp[0]);
        TEST_ASSERT_EQUAL_HEX8(0x01, rsp[1]);
    }
}

static void test_partial_callbacks(void)
{
    start(); /* holding only */
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(4, rtu_xfer(1, (const uint8_t[]){0x03, 0, 0, 0, 1}, 5, rsp));
    TEST_ASSERT_EQUAL_INT(2, rtu_xfer(1, (const uint8_t[]){0x04, 0, 0, 0, 1}, 5, rsp));
    TEST_ASSERT_EQUAL_HEX8(0x84, rsp[0]);
    TEST_ASSERT_EQUAL_INT(2, rtu_xfer(1, (const uint8_t[]){0x0F, 0, 0, 0, 1, 1, 1}, 7, rsp));
    TEST_ASSERT_EQUAL_HEX8(0x8F, rsp[0]);
}

static void test_default_slave_id(void)
{
    start();
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(4, rtu_xfer(1, (const uint8_t[]){0x11}, 1, rsp));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(((const uint8_t[]){0x11, 2, 0x00, 0xFF}), rsp, 4);
}

static void test_slave_id_arguments(void)
{
    start();
    TEST_ASSERT_EQUAL(MB_EINVAL, mb_set_slave_id(&mb, 1, true, NULL, 3));
    TEST_ASSERT_EQUAL(MB_OK, mb_set_slave_id(&mb, 1, true, NULL, 0));
}

static mb_exception_t handler_ok(mb_t *m, const mb_request_t *req, uint8_t *pdu, uint16_t *len)
{
    (void)req;
    (void)m;
    (void)pdu;
    *len = 1;
    return MB_EX_NONE;
}

static void test_handler_table_full(void)
{
    start();
    /* MB_FUNC_HANDLERS_MAX (16) minus the 12 built-in handlers */
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb, 0x41, handler_ok));
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb, 0x42, handler_ok));
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb, 0x43, handler_ok));
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb, 0x44, handler_ok));
    TEST_ASSERT_EQUAL(MB_ENORES, mb_register_handler(&mb, 0x45, handler_ok));
    /* replacing still works when full */
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb, 0x03, handler_ok));
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb, 0x44, handler_ok));
    /* freeing a slot makes room */
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb, 0x42, NULL));
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb, 0x45, handler_ok));
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(1, rtu_xfer(1, (const uint8_t[]){0x45}, 1, rsp));
    TEST_ASSERT_EQUAL_INT(2, rtu_xfer(1, (const uint8_t[]){0x42}, 1, rsp));
    TEST_ASSERT_EQUAL_HEX8(0xC2, rsp[0]);
}

static void test_registering_after_a_hole_does_not_duplicate(void)
{
    start();
    /* Free an early slot, then re-register a code that lives in a later
     * slot: it must be replaced in place, not added a second time. */
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb, MB_FUNC_OTHER_REPORT_SLAVEID, NULL));
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb, 0x03, handler_ok));
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb, 0x03, NULL));
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(2, rtu_xfer(1, (const uint8_t[]){0x03, 0, 0, 0, 1}, 5, rsp));
    TEST_ASSERT_EQUAL_HEX8(0x83, rsp[0]);
}

static mb_exception_t handler_too_long(mb_t *m, const mb_request_t *req, uint8_t *pdu,
                                       uint16_t *len)
{
    (void)req;
    (void)m;
    (void)pdu;
    *len = MB_PDU_SIZE_MAX + 1;
    return MB_EX_NONE;
}

static mb_exception_t handler_empty(mb_t *m, const mb_request_t *req, uint8_t *pdu, uint16_t *len)
{
    (void)req;
    (void)m;
    (void)pdu;
    *len = 0;
    return MB_EX_NONE;
}

static void test_invalid_handler_response_becomes_device_failure(void)
{
    start();
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb, 0x41, handler_too_long));
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb, 0x42, handler_empty));
    uint8_t rsp[300];
    TEST_ASSERT_EQUAL_INT(2, rtu_xfer(1, (const uint8_t[]){0x41}, 1, rsp));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(((const uint8_t[]){0xC1, 0x04}), rsp, 2);
    TEST_ASSERT_EQUAL_INT(2, rtu_xfer(1, (const uint8_t[]){0x42}, 1, rsp));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(((const uint8_t[]){0xC2, 0x04}), rsp, 2);
}

static void test_user_pointer(void)
{
    start();
    TEST_ASSERT_EQUAL_PTR(&model, mb_get_user(&mb));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_null_arguments);
    RUN_TEST(test_serial_parameters_are_checked);
    RUN_TEST(test_stop_bits_default_to_one);
    RUN_TEST(test_required_port_functions);
    RUN_TEST(test_serial_io_functions_are_required);
    RUN_TEST(test_optional_port_functions);
    RUN_TEST(test_event_functions_come_in_pairs);
    RUN_TEST(test_tx_delay_requires_delay_function);
    RUN_TEST(test_serial_init_failure);
    RUN_TEST(test_tcp_init_failure_leaves_instance_unusable);
    RUN_TEST(test_tcp_port_number);
    RUN_TEST(test_tcp_send_failure_is_reported);
    RUN_TEST(test_tcp_disable_and_close);
    RUN_TEST(test_zeroed_instance_is_not_initialised);
    RUN_TEST(test_close_releases_serial_and_timer);
    RUN_TEST(test_disable_during_transmission);
    RUN_TEST(test_event_pending);
    RUN_TEST(test_critical_sections_are_used);
    RUN_TEST(test_critical_section_functions_are_required);
    RUN_TEST(test_tx_delay);
    RUN_TEST(test_tx_delay_in_ascii_and_rtu);
    RUN_TEST(test_missing_callbacks_give_illegal_function);
    RUN_TEST(test_partial_callbacks);
    RUN_TEST(test_default_slave_id);
    RUN_TEST(test_slave_id_arguments);
    RUN_TEST(test_handler_table_full);
    RUN_TEST(test_registering_after_a_hole_does_not_duplicate);
    RUN_TEST(test_invalid_handler_response_becomes_device_failure);
    RUN_TEST(test_user_pointer);
    return UNITY_END();
}
