/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Harness implementation: one modbusfree instance on a fake port,
 * with the register model behind its callbacks.
 *
 * Built twice: with the stack's built-in event slot, and with H_PORT_EVENTS
 * using an event queue provided by the port.
 */
#include "fake_port.h"
#include "harness.h"
#include "model.h"
#include "unity.h"

#include "modbusfree.h"

#include <string.h>

#ifdef H_PORT_EVENTS
#define USE_PORT_EVENTS true
#else
#define USE_PORT_EVENTS false
#endif

/* The harness codes mirror mb_err_t. */
typedef char h_codes_match[(H_OK == (int)MB_OK && H_ENOREG == (int)MB_ENOREG &&
                            H_EINVAL == (int)MB_EINVAL && H_EPORTERR == (int)MB_EPORTERR &&
                            H_ENORES == (int)MB_ENORES && H_EIO == (int)MB_EIO &&
                            H_EILLSTATE == (int)MB_EILLSTATE && H_ETIMEDOUT == (int)MB_ETIMEDOUT)
                               ? 1
                               : -1];

static mb_t g_mb;
static fake_port_t g_port;
static h_mode_t g_mode;
static uint8_t g_address;
static unsigned g_handler_calls;

/* ----------------------------- callbacks ------------------------------ */

static mb_err_t cb_input(void *user, uint8_t *buf, uint16_t address, uint16_t count)
{
    return (mb_err_t)model_input(user, buf, address, count);
}

static mb_err_t cb_holding(void *user, uint8_t *buf, uint16_t address, uint16_t count,
                           mb_reg_mode_t mode)
{
    return (mb_err_t)model_holding(user, buf, address, count, mode == MB_REG_WRITE);
}

static mb_err_t cb_coils(void *user, uint8_t *buf, uint16_t address, uint16_t count,
                         mb_reg_mode_t mode)
{
    return (mb_err_t)model_coils(user, buf, address, count, mode == MB_REG_WRITE);
}

static mb_err_t cb_discrete(void *user, uint8_t *buf, uint16_t address, uint16_t count)
{
    return (mb_err_t)model_discrete(user, buf, address, count);
}

static mb_err_t cb_file(void *user, uint8_t *buf, uint16_t file, uint16_t record, uint16_t count,
                        mb_reg_mode_t mode)
{
    return (mb_err_t)model_file(user, buf, file, record, count, mode == MB_REG_WRITE);
}

static const mb_callbacks_t callbacks = {
    .input = cb_input,
    .holding = cb_holding,
    .coils = cb_coils,
    .discrete = cb_discrete,
    .file = cb_file,
};

/* -------------------------- custom handlers --------------------------- */

static mb_exception_t handler_a(mb_t *mb, uint8_t *pdu, uint16_t *len)
{
    TEST_ASSERT_EQUAL_PTR(&g_mb, mb);
    g_handler_calls++;
    pdu[1] = 0xA1;
    *len = 2;
    return MB_EX_NONE;
}

static mb_exception_t handler_b(mb_t *mb, uint8_t *pdu, uint16_t *len)
{
    (void)mb;
    g_handler_calls++;
    pdu[1] = 0xB2;
    *len = 2;
    return MB_EX_NONE;
}

static mb_exception_t handler_exc(mb_t *mb, uint8_t *pdu, uint16_t *len)
{
    (void)mb;
    (void)pdu;
    (void)len;
    g_handler_calls++;
    return MB_EX_SLAVE_DEVICE_FAILURE;
}

static const struct
{
    uint8_t fc;
    mb_handler_t fn;
} defaults[] = {
    {MB_FUNC_OTHER_REPORT_SLAVEID, mb_func_report_slave_id},
    {MB_FUNC_READ_INPUT_REGISTER, mb_func_read_input_registers},
    {MB_FUNC_READ_HOLDING_REGISTER, mb_func_read_holding_registers},
    {MB_FUNC_WRITE_MULTIPLE_REGISTERS, mb_func_write_multiple_holding_registers},
    {MB_FUNC_WRITE_REGISTER, mb_func_write_holding_register},
    {MB_FUNC_READWRITE_MULTIPLE_REGISTERS, mb_func_read_write_multiple_holding_registers},
    {MB_FUNC_READ_COILS, mb_func_read_coils},
    {MB_FUNC_WRITE_SINGLE_COIL, mb_func_write_coil},
    {MB_FUNC_WRITE_MULTIPLE_COILS, mb_func_write_multiple_coils},
    {MB_FUNC_READ_DISCRETE_INPUTS, mb_func_read_discrete_inputs},
    {MB_FUNC_WRITE_FILE_RECORD, mb_func_write_file_record},
    {MB_FUNC_READ_FILE_RECORD, mb_func_read_file_record},
};

int h_register_handler(uint8_t function_code, h_handler_t kind)
{
    mb_handler_t fn = NULL;
    switch (kind)
    {
    case H_HANDLER_NONE:
        break;
    case H_HANDLER_A:
        fn = handler_a;
        break;
    case H_HANDLER_B:
        fn = handler_b;
        break;
    case H_HANDLER_EXCEPTION:
        fn = handler_exc;
        break;
    case H_HANDLER_DEFAULT:
        for (size_t i = 0; i < sizeof(defaults) / sizeof(defaults[0]); i++)
        {
            if (defaults[i].fc == function_code)
            {
                fn = defaults[i].fn;
            }
        }
        TEST_ASSERT_NOT_NULL(fn);
        break;
    }
    return mb_register_handler(&g_mb, function_code, fn);
}

unsigned h_handler_calls(void)
{
    return g_handler_calls;
}

int h_set_slave_id(uint8_t id, bool running, const uint8_t *extra, uint16_t extra_len)
{
    return mb_set_slave_id(&g_mb, id, running, extra, extra_len);
}

/* ----------------------------- life cycle ----------------------------- */

int h_init_only(h_mode_t mode, uint8_t slave_address, uint32_t baud)
{
    model_reset(&g_model);
    fake_reset(&g_port, &g_mb, USE_PORT_EVENTS);
    memset(&g_mb, 0xA5, sizeof(g_mb)); /* mb_init must not rely on zeroed memory */
    g_mode = mode;
    g_address = slave_address;
    g_handler_calls = 0;

    mb_config_t cfg = {
        .mode = mode == H_RTU     ? MB_MODE_RTU
                : mode == H_ASCII ? MB_MODE_ASCII
                                  : MB_MODE_TCP,
        .port = fake_ops_for(&g_port),
        .port_ctx = &g_port,
        .callbacks = &callbacks,
        .user = &g_model,
        .slave_address = slave_address,
        .baud_rate = baud,
        .parity = MB_PAR_EVEN,
        .stop_bits = 1,
        .tcp_port = 502,
    };
    return mb_init(&g_mb, &cfg);
}

void h_setup(h_mode_t mode, uint8_t slave_address, uint32_t baud)
{
    TEST_ASSERT_EQUAL(H_OK, h_init_only(mode, slave_address, baud));
    TEST_ASSERT_EQUAL(H_OK, h_enable());
    if (mode == H_RTU)
    {
        TEST_ASSERT_TRUE(h_timer_fire());
    }
    TEST_ASSERT_EQUAL(H_OK, h_run());
    h_tx_clear();
}

int h_enable(void)
{
    return mb_enable(&g_mb);
}

int h_disable(void)
{
    return mb_disable(&g_mb);
}

int h_close(void)
{
    return mb_close(&g_mb);
}

int h_poll(void)
{
    return mb_poll(&g_mb);
}

void h_teardown(void)
{
    (void)mb_disable(&g_mb);
    (void)mb_close(&g_mb);
}

h_mode_t h_mode(void)
{
    return g_mode;
}

uint8_t h_slave_address(void)
{
    return g_address;
}

/* ------------------------------- serial ------------------------------- */

void h_rx_bytes(const uint8_t *data, size_t len)
{
    fake_rx(&g_port, data, len);
}

bool h_timer_fire(void)
{
    return fake_timer_fire(&g_port);
}

bool h_timer_enabled(void)
{
    return g_port.timer_en;
}

uint32_t h_timer_timeout_50us(void)
{
    return g_port.timeout_50us;
}

bool h_serial_rx_enabled(void)
{
    return g_port.rx_en;
}

bool h_serial_tx_enabled(void)
{
    return g_port.tx_en;
}

uint32_t h_serial_baud(void)
{
    return g_port.baud;
}

uint8_t h_serial_data_bits(void)
{
    return g_port.data_bits;
}

int h_serial_parity(void)
{
    return (int)g_port.parity;
}

uint8_t h_serial_stop_bits(void)
{
    return g_port.stop_bits;
}

unsigned h_serial_close_calls(void)
{
    return g_mode == H_TCP ? g_port.tcp_close_calls : g_port.serial_close_calls;
}

/* ----------------------------- event loop ----------------------------- */

int h_run(void)
{
    return fake_run(&g_port);
}

bool h_event_pending(void)
{
    return fake_event_pending(&g_port);
}

const uint8_t *h_tx_data(void)
{
    return g_port.tx;
}

size_t h_tx_len(void)
{
    return g_port.txlen;
}

void h_tx_clear(void)
{
    g_port.txlen = 0;
}

/* -------------------------------- TCP --------------------------------- */

void h_tcp_request(const uint8_t *adu, size_t len)
{
    fake_tcp_request(&g_port, adu, len);
}

unsigned h_tcp_responses(void)
{
    return g_port.tcp_responses;
}
