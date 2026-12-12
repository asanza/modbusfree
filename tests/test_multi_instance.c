/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Several independent instances in one program: each has its own port,
 * register model, handler table and slave id, and traffic on one never
 * affects another, even when their interrupts interleave.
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

#define N 3

static mb_t mb[N];
static fake_port_t port[N];
static model_t models[N];

static mb_err_t cb_holding(void *user, const mb_request_t *req, uint8_t *buf)
{
    return (mb_err_t)model_holding(user, buf, req->address, req->count, req->mode == MB_REG_WRITE);
}

static mb_err_t cb_coils(void *user, const mb_request_t *req, uint8_t *buf)
{
    return (mb_err_t)model_coils(user, buf, req->address, req->count, req->mode == MB_REG_WRITE);
}

static const mb_callbacks_t callbacks = {.holding = cb_holding, .coils = cb_coils};

static void start(int i, mb_mode_t mode, uint8_t address)
{
    model_reset(&models[i]);
    /* make every model distinguishable */
    for (int r = 0; r < M_HOLDING_N; r++)
    {
        models[i].holding[r] = (uint16_t)((i + 1) << 12 | r);
    }
    fake_reset(&port[i], &mb[i], USE_PORT_EVENTS);
    mb_config_t cfg = {
        .mode = mode,
        .port = fake_ops_for(&port[i]),
        .port_ctx = &port[i],
        .callbacks = &callbacks,
        .user = &models[i],
        .slave_address = address,
        .baud_rate = 9600,
        .parity = MB_PAR_NONE,
        .stop_bits = 2,
    };
    TEST_ASSERT_EQUAL(MB_OK, mb_init(&mb[i], &cfg));
    TEST_ASSERT_EQUAL(MB_OK, mb_enable(&mb[i]));
    if (mode == MB_MODE_RTU)
    {
        TEST_ASSERT_TRUE(fake_timer_fire(&port[i]));
    }
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port[i]));
}

void setUp(void)
{
    memset(mb, 0, sizeof(mb));
}

void tearDown(void)
{
    for (int i = 0; i < N; i++)
    {
        (void)mb_disable(&mb[i]);
        (void)mb_close(&mb[i]);
    }
}

/* Reads one holding register through instance i (RTU or ASCII framing).
 * Returns the value, or -1 if there was no response. */
static long read_reg(int i, uint8_t address, uint16_t reg, bool ascii)
{
    uint8_t pdu[] = {0x03, (uint8_t)(reg >> 8), (uint8_t)reg, 0, 1};
    uint8_t frame[64];
    size_t n = ascii ? ascii_frame(address, pdu, sizeof(pdu), frame)
                     : rtu_frame(address, pdu, sizeof(pdu), frame);
    port[i].txlen = 0;
    fake_rx(&port[i], frame, n);
    if (!ascii)
    {
        TEST_ASSERT_TRUE(fake_timer_fire(&port[i]));
    }
    (void)fake_run(&port[i]);
    if (port[i].txlen == 0)
    {
        return -1;
    }
    uint8_t raw[64];
    const uint8_t *p = port[i].tx;
    if (ascii)
    {
        TEST_ASSERT_EQUAL_INT(6, ascii_decode(port[i].tx, port[i].txlen, raw));
        p = raw;
    }
    else
    {
        TEST_ASSERT_EQUAL_HEX16(0, ref_crc16(p, port[i].txlen));
    }
    return (long)((p[3] << 8) | p[4]);
}

static void test_two_rtu_instances_are_independent(void)
{
    start(0, MB_MODE_RTU, 1);
    start(1, MB_MODE_RTU, 2);

    TEST_ASSERT_EQUAL_HEX32(0x1005, read_reg(0, 1, 5, false));
    TEST_ASSERT_EQUAL_HEX32(0x2005, read_reg(1, 2, 5, false));
    /* each instance only answers its own address */
    TEST_ASSERT_EQUAL_INT32(-1, read_reg(0, 2, 5, false));
    TEST_ASSERT_EQUAL_INT32(-1, read_reg(1, 1, 5, false));
    /* requests for the other address never reached the models */
    TEST_ASSERT_EQUAL_UINT32(1, models[0].calls);
    TEST_ASSERT_EQUAL_UINT32(1, models[1].calls);
}

static void test_same_address_on_two_buses(void)
{
    start(0, MB_MODE_RTU, 7);
    start(1, MB_MODE_RTU, 7);
    TEST_ASSERT_EQUAL_HEX32(0x1009, read_reg(0, 7, 9, false));
    TEST_ASSERT_EQUAL_HEX32(0x2009, read_reg(1, 7, 9, false));
}

static void test_each_instance_has_its_own_port_settings(void)
{
    start(0, MB_MODE_RTU, 1);
    start(1, MB_MODE_ASCII, 1);
    TEST_ASSERT_EQUAL_UINT8(8, port[0].data_bits);
    TEST_ASSERT_EQUAL_UINT8(7, port[1].data_bits);
    TEST_ASSERT_EQUAL_UINT8(2, port[0].stop_bits);
    TEST_ASSERT_EQUAL(MB_PAR_NONE, port[1].parity);
    TEST_ASSERT_EQUAL_UINT16(80, port[0].timeout_50us);
    TEST_ASSERT_EQUAL_UINT16(20000, port[1].timeout_50us);
}

static void test_interleaved_reception(void)
{
    /* Both UARTs receive at the same time: their interrupts interleave. */
    start(0, MB_MODE_RTU, 1);
    start(1, MB_MODE_RTU, 2);
    start(2, MB_MODE_ASCII, 3);

    uint8_t f0[64], f1[64], f2[64];
    size_t n0 = rtu_frame(1, (const uint8_t[]){0x06, 0, 10, 0xAA, 0x01}, 5, f0);
    size_t n1 = rtu_frame(2, (const uint8_t[]){0x06, 0, 10, 0xBB, 0x02}, 5, f1);
    size_t n2 = ascii_frame(3, (const uint8_t[]){0x06, 0, 10, 0xCC, 0x03}, 5, f2);
    for (size_t k = 0; k < n2; k++)
    {
        if (k < n0)
        {
            fake_rx(&port[0], &f0[k], 1);
        }
        if (k < n1)
        {
            fake_rx(&port[1], &f1[k], 1);
        }
        fake_rx(&port[2], &f2[k], 1);
    }
    TEST_ASSERT_TRUE(fake_timer_fire(&port[1]));
    TEST_ASSERT_TRUE(fake_timer_fire(&port[0]));
    for (int i = N - 1; i >= 0; i--)
    {
        port[i].txlen = 0;
        TEST_ASSERT_EQUAL(MB_OK, fake_run(&port[i]));
    }

    TEST_ASSERT_EQUAL_HEX16(0xAA01, models[0].holding[10]);
    TEST_ASSERT_EQUAL_HEX16(0xBB02, models[1].holding[10]);
    TEST_ASSERT_EQUAL_HEX16(0xCC03, models[2].holding[10]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(f0, port[0].tx, n0); /* FC06 echoes */
    TEST_ASSERT_EQUAL_HEX8_ARRAY(f1, port[1].tx, n1);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(f2, port[2].tx, n2);
}

static void test_interleaved_poll_between_steps(void)
{
    /* One instance is mid-response while the others receive and poll. */
    start(0, MB_MODE_RTU, 1);
    start(1, MB_MODE_RTU, 1);

    uint8_t f[64];
    size_t n = rtu_frame(1, (const uint8_t[]){0x03, 0, 0, 0, 3}, 5, f);
    fake_rx(&port[0], f, n);
    TEST_ASSERT_TRUE(fake_timer_fire(&port[0]));
    (void)mb_poll(&mb[0]); /* executed: transmitter enabled */
    TEST_ASSERT_TRUE(port[0].tx_en);

    fake_rx(&port[1], f, n);
#if !MB_SER_BUFFERED_IO
    (void)mb_port_on_tx_empty(&mb[0]);
#endif
    TEST_ASSERT_TRUE(fake_timer_fire(&port[1]));
#if !MB_SER_BUFFERED_IO
    (void)mb_port_on_tx_empty(&mb[0]);
#endif
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port[1]));
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port[0]));

    TEST_ASSERT_EQUAL(11, port[0].txlen);
    TEST_ASSERT_EQUAL(11, port[1].txlen);
    TEST_ASSERT_EQUAL_HEX8(0x10, port[0].tx[3]);
    TEST_ASSERT_EQUAL_HEX8(0x20, port[1].tx[3]);
}

static mb_exception_t custom(mb_t *m, const mb_request_t *req, uint8_t *pdu, uint16_t *len)
{
    (void)req;
    model_t *model = mb_get_user(m);
    pdu[1] = (uint8_t)(model->holding[0] >> 12);
    *len = 2;
    return MB_EX_NONE;
}

static void test_handler_tables_are_per_instance(void)
{
    start(0, MB_MODE_RTU, 1);
    start(1, MB_MODE_RTU, 1);
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb[0], 0x41, custom));
    TEST_ASSERT_EQUAL(MB_OK, mb_register_handler(&mb[1], 0x03, NULL));

    uint8_t f[16];
    size_t n = rtu_frame(1, (const uint8_t[]){0x41}, 1, f);
    for (int i = 0; i < 2; i++)
    {
        port[i].txlen = 0;
        fake_rx(&port[i], f, n);
        TEST_ASSERT_TRUE(fake_timer_fire(&port[i]));
        (void)fake_run(&port[i]);
    }
    TEST_ASSERT_EQUAL_HEX8(0x41, port[0].tx[1]);
    TEST_ASSERT_EQUAL_HEX8(0x01, port[0].tx[2]); /* model 0 marker */
    TEST_ASSERT_EQUAL_HEX8(0xC1, port[1].tx[1]); /* not registered there */

    TEST_ASSERT_EQUAL_HEX32(0x1000, read_reg(0, 1, 0, false));
    (void)read_reg(1, 1, 0, false);
    TEST_ASSERT_EQUAL_HEX8(0x83, port[1].tx[1]); /* FC03 removed on instance 1 only */
}

static void test_slave_ids_are_per_instance(void)
{
    start(0, MB_MODE_RTU, 1);
    start(1, MB_MODE_ASCII, 1);
    TEST_ASSERT_EQUAL(MB_OK, mb_set_slave_id(&mb[0], 0x10, true, (const uint8_t *)"A", 1));
    TEST_ASSERT_EQUAL(MB_OK, mb_set_slave_id(&mb[1], 0x20, false, NULL, 0));

    uint8_t f[32];
    size_t n = rtu_frame(1, (const uint8_t[]){0x11}, 1, f);
    port[0].txlen = 0;
    fake_rx(&port[0], f, n);
    TEST_ASSERT_TRUE(fake_timer_fire(&port[0]));
    (void)fake_run(&port[0]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(((const uint8_t[]){0x01, 0x11, 3, 0x10, 0xFF, 'A'}), port[0].tx,
                                 6);

    n = ascii_frame(1, (const uint8_t[]){0x11}, 1, f);
    port[1].txlen = 0;
    fake_rx(&port[1], f, n);
    (void)fake_run(&port[1]);
    uint8_t raw[16];
    TEST_ASSERT_EQUAL_INT(6, ascii_decode(port[1].tx, port[1].txlen, raw));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(((const uint8_t[]){0x01, 0x11, 2, 0x20, 0x00}), raw, 5);
}

static void test_disabling_one_instance_leaves_the_others_running(void)
{
    start(0, MB_MODE_RTU, 1);
    start(1, MB_MODE_RTU, 2);
    TEST_ASSERT_EQUAL(MB_OK, mb_disable(&mb[0]));
    TEST_ASSERT_EQUAL(MB_OK, mb_close(&mb[0]));
    TEST_ASSERT_EQUAL_UINT(1, port[0].serial_close_calls);
    TEST_ASSERT_EQUAL_UINT(0, port[1].serial_close_calls);
    TEST_ASSERT_FALSE(port[0].rx_en);
    TEST_ASSERT_FALSE(port[0].timer_en);
    TEST_ASSERT_EQUAL_HEX32(0x2000, read_reg(1, 2, 0, false));
    /* events for a closed instance are ignored */
#if MB_SER_BUFFERED_IO
    TEST_ASSERT_FALSE(mb_port_on_rx_bytes(&mb[0], (const uint8_t *)"x", 1));
#else
    TEST_ASSERT_FALSE(mb_port_on_rx(&mb[0]));
#endif
    TEST_ASSERT_FALSE(mb_port_on_timer(&mb[0]));
    TEST_ASSERT_EQUAL(MB_EILLSTATE, mb_poll(&mb[0]));
}

static void test_serial_and_tcp_together(void)
{
    start(0, MB_MODE_RTU, 1);
    start(1, MB_MODE_TCP, 0);
    start(2, MB_MODE_ASCII, 9);

    uint8_t adu[32];
    size_t n = tcp_adu(0x0102, 0x33, (const uint8_t[]){0x03, 0, 4, 0, 1}, 5, adu);
    fake_tcp_request(&port[1], adu, n);
    TEST_ASSERT_EQUAL_HEX32(0x1004, read_reg(0, 1, 4, false));
    TEST_ASSERT_EQUAL_HEX32(0x3004, read_reg(2, 9, 4, true));
    TEST_ASSERT_EQUAL(MB_OK, fake_run(&port[1]));
    TEST_ASSERT_EQUAL_UINT(1, port[1].tcp_responses);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(
        ((const uint8_t[]){0x01, 0x02, 0, 0, 0, 5, 0x33, 0x03, 2, 0x20, 0x04}), port[1].tx, 11);
}

static void test_many_rounds_with_random_interleaving(void)
{
    start(0, MB_MODE_RTU, 1);
    start(1, MB_MODE_RTU, 2);
    start(2, MB_MODE_ASCII, 3);
    uint32_t x = 99;
    for (int round = 0; round < 300; round++)
    {
        x = x * 1103515245u + 12345u;
        int i = (int)((x >> 16) % N);
        uint16_t reg = (uint16_t)((x >> 8) % 200);
        uint16_t value = (uint16_t)(x >> 3);
        models[i].holding[reg] = value;
        TEST_ASSERT_EQUAL_HEX32(value, read_reg(i, (uint8_t)(i + 1), reg, i == 2));
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_two_rtu_instances_are_independent);
    RUN_TEST(test_same_address_on_two_buses);
    RUN_TEST(test_each_instance_has_its_own_port_settings);
    RUN_TEST(test_interleaved_reception);
    RUN_TEST(test_interleaved_poll_between_steps);
    RUN_TEST(test_handler_tables_are_per_instance);
    RUN_TEST(test_slave_ids_are_per_instance);
    RUN_TEST(test_disabling_one_instance_leaves_the_others_running);
    RUN_TEST(test_serial_and_tcp_together);
    RUN_TEST(test_many_rounds_with_random_interleaving);
    return UNITY_END();
}
