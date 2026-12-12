/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 */
#include "fake_port.h"

#include "unity.h"

#include <string.h>

#define FP(ctx) ((fake_port_t *)(ctx))

static bool serial_init(void *ctx, uint32_t baud, uint8_t data_bits, mb_parity_t parity,
                        uint8_t stop_bits)
{
    fake_port_t *fp = FP(ctx);
    fp->serial_init_calls++;
    fp->baud = baud;
    fp->data_bits = data_bits;
    fp->parity = parity;
    fp->stop_bits = stop_bits;
    return !fp->fail_serial_init;
}

static void serial_close(void *ctx)
{
    FP(ctx)->serial_close_calls++;
}

static void serial_enable(void *ctx, bool rx, bool tx)
{
    FP(ctx)->rx_en = rx;
    FP(ctx)->tx_en = tx;
}

static bool serial_get_byte(void *ctx, uint8_t *byte)
{
    fake_port_t *fp = FP(ctx);
    TEST_ASSERT_TRUE_MESSAGE(fp->in_rx_isr, "get_byte outside of the receive interrupt");
    *byte = fp->rx_byte;
    return true;
}

static bool serial_put_byte(void *ctx, uint8_t byte)
{
    fake_port_t *fp = FP(ctx);
    TEST_ASSERT_TRUE_MESSAGE(fp->tx_en, "put_byte with transmitter disabled");
    TEST_ASSERT_TRUE(fp->txlen < sizeof(fp->tx));
    fp->tx[fp->txlen++] = byte;
    return true;
}

static bool serial_send(void *ctx, const uint8_t *data, uint16_t len)
{
    fake_port_t *fp = FP(ctx);
    TEST_ASSERT_TRUE_MESSAGE(fp->tx_en, "serial_send with transmitter disabled");
    TEST_ASSERT_FALSE_MESSAGE(fp->tx_busy, "serial_send while a block is in flight");
    TEST_ASSERT_TRUE(len > 0 && fp->txlen + len <= sizeof(fp->tx));
    fp->send_calls++;
    if (fp->fail_send)
    {
        return false;
    }
    memcpy(&fp->tx[fp->txlen], data, len);
    fp->txlen += len;
    if (len > fp->max_send_len)
    {
        fp->max_send_len = len;
    }
    fp->tx_busy = true;
    return true;
}

static bool timer_init(void *ctx, uint16_t timeout_50us)
{
    FP(ctx)->timeout_50us = timeout_50us;
    return !FP(ctx)->fail_timer_init;
}

static void timer_close(void *ctx)
{
    FP(ctx)->timer_close_calls++;
}

static void timer_enable(void *ctx)
{
    FP(ctx)->timer_en = true;
}

static void timer_disable(void *ctx)
{
    FP(ctx)->timer_en = false;
}

static void delay_ms(void *ctx, uint16_t ms)
{
    FP(ctx)->delay_calls++;
    FP(ctx)->last_delay_ms = ms;
}

static bool tcp_init(void *ctx, uint16_t port)
{
    FP(ctx)->tcp_port = port;
    return !FP(ctx)->fail_tcp_init;
}

static void tcp_close(void *ctx)
{
    FP(ctx)->tcp_close_calls++;
}

static void tcp_disable(void *ctx)
{
    FP(ctx)->tcp_disable_calls++;
}

static bool tcp_send(void *ctx, const uint8_t *adu, uint16_t len)
{
    fake_port_t *fp = FP(ctx);
    TEST_ASSERT_TRUE(len <= sizeof(fp->tx));
    if (fp->fail_tcp_send)
    {
        return false;
    }
    memcpy(fp->tx, adu, len);
    fp->txlen = len;
    fp->tcp_responses++;
    return true;
}

static bool event_post(void *ctx, mb_event_t event)
{
    FP(ctx)->ev = event;
    FP(ctx)->ev_pending = true;
    return true;
}

static bool event_get(void *ctx, mb_event_t *event)
{
    if (!FP(ctx)->ev_pending)
    {
        return false;
    }
    *event = FP(ctx)->ev;
    FP(ctx)->ev_pending = false;
    return true;
}

static void enter_critical(void *ctx)
{
    fake_port_t *fp = FP(ctx);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, fp->critical_depth, "nested critical section");
    fp->critical_depth++;
    fp->critical_sections++;
}

static void exit_critical(void *ctx)
{
    fake_port_t *fp = FP(ctx);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, fp->critical_depth, "unbalanced critical section");
    fp->critical_depth--;
}

const mb_port_ops_t fake_ops = {
    .serial_init = serial_init,
    .serial_close = serial_close,
    .serial_enable = serial_enable,
    .serial_get_byte = serial_get_byte,
    .serial_put_byte = serial_put_byte,
    .timer_init = timer_init,
    .timer_close = timer_close,
    .timer_enable = timer_enable,
    .timer_disable = timer_disable,
    .delay_ms = delay_ms,
    .tcp_init = tcp_init,
    .tcp_close = tcp_close,
    .tcp_disable = tcp_disable,
    .tcp_send = tcp_send,
    .enter_critical = enter_critical,
    .exit_critical = exit_critical,
};

const mb_port_ops_t fake_ops_events = {
    .serial_init = serial_init,
    .serial_close = serial_close,
    .serial_enable = serial_enable,
    .serial_get_byte = serial_get_byte,
    .serial_put_byte = serial_put_byte,
    .timer_init = timer_init,
    .timer_close = timer_close,
    .timer_enable = timer_enable,
    .timer_disable = timer_disable,
    .delay_ms = delay_ms,
    .tcp_init = tcp_init,
    .tcp_close = tcp_close,
    .tcp_disable = tcp_disable,
    .tcp_send = tcp_send,
    .event_post = event_post,
    .event_get = event_get,
    .enter_critical = enter_critical,
    .exit_critical = exit_critical,
};

const mb_port_ops_t fake_ops_buffered = {
    .serial_init = serial_init,
    .serial_close = serial_close,
    .serial_enable = serial_enable,
    .serial_send = serial_send,
    .timer_init = timer_init,
    .timer_close = timer_close,
    .timer_enable = timer_enable,
    .timer_disable = timer_disable,
    .delay_ms = delay_ms,
    .tcp_init = tcp_init,
    .tcp_close = tcp_close,
    .tcp_disable = tcp_disable,
    .tcp_send = tcp_send,
    .enter_critical = enter_critical,
    .exit_critical = exit_critical,
};

#ifdef H_BUFFERED_IO
#define BUFFERED_DEFAULT true
#else
#define BUFFERED_DEFAULT false
#endif

void fake_reset(fake_port_t *fp, mb_t *mb, bool port_events)
{
    memset(fp, 0, sizeof(*fp));
    fp->mb = mb;
    fp->port_events = port_events;
    fp->buffered = BUFFERED_DEFAULT;
    fp->rx_chunk = 5;  /* splits frames at odd places */
    fp->tcp_chunk = 5; /* splits MBAP headers too */
}

const mb_port_ops_t *fake_ops_for(const fake_port_t *fp)
{
    if (fp->buffered)
    {
        TEST_ASSERT_FALSE_MESSAGE(fp->port_events, "no buffered table with port events");
        return &fake_ops_buffered;
    }
    return fp->port_events ? &fake_ops_events : &fake_ops;
}

static void assert_no_critical(const fake_port_t *fp)
{
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, fp->critical_depth, "critical section left open");
}

void fake_rx(fake_port_t *fp, const uint8_t *data, size_t len)
{
    assert_no_critical(fp);
    if (fp->buffered)
    {
        size_t chunk = fp->rx_chunk != 0 ? fp->rx_chunk : len;
        for (size_t i = 0; i < len; i += chunk)
        {
            size_t n = len - i < chunk ? len - i : chunk;
            if (fp->rx_en)
            {
                (void)mb_port_on_rx_bytes(fp->mb, &data[i], (uint16_t)n);
            }
        }
        return;
    }
    for (size_t i = 0; i < len; i++)
    {
        fp->rx_byte = data[i];
        if (fp->rx_en)
        {
            fp->in_rx_isr = true;
            (void)mb_port_on_rx(fp->mb);
            fp->in_rx_isr = false;
        }
    }
}

void fake_rx_frame(fake_port_t *fp, const uint8_t *data, size_t len)
{
    assert_no_critical(fp);
    if (fp->rx_en)
    {
        (void)mb_port_on_rx_frame(fp->mb, data, (uint16_t)len);
    }
}

bool fake_timer_fire(fake_port_t *fp)
{
    assert_no_critical(fp);
    if (!fp->timer_en)
    {
        return false;
    }
    (void)mb_port_on_timer(fp->mb);
    return true;
}

bool fake_event_pending(const fake_port_t *fp)
{
    return fp->port_events ? fp->ev_pending : mb_event_pending(fp->mb);
}

int fake_run(fake_port_t *fp)
{
    int first = MB_OK;
    for (int i = 0; i < 5000; i++)
    {
        bool progressed = false;
        if (fake_event_pending(fp))
        {
            int st = mb_poll(fp->mb);
            if (st != MB_OK && first == MB_OK)
            {
                first = st;
            }
            progressed = true;
            size_t before = fp->tcp_rx_len;
            fake_tcp_feed(fp);
            progressed = progressed || fp->tcp_rx_len != before;
        }
        if (fp->buffered)
        {
            if (fp->tx_busy)
            {
                /* The block has left the transmitter. */
                fp->tx_busy = false;
                (void)mb_port_on_tx_done(fp->mb);
                progressed = true;
            }
        }
        else if (fp->tx_en)
        {
            (void)mb_port_on_tx_empty(fp->mb);
            progressed = true;
        }
        assert_no_critical(fp);
        if (!progressed)
        {
            return first;
        }
    }
    TEST_FAIL_MESSAGE("stack did not become idle");
    return first;
}

void fake_tcp_feed(fake_port_t *fp)
{
    assert_no_critical(fp);
    while (fp->tcp_rx_len > 0)
    {
        size_t n =
            fp->tcp_chunk != 0 && fp->tcp_chunk < fp->tcp_rx_len ? fp->tcp_chunk : fp->tcp_rx_len;
        uint16_t taken = 0xFFFF;
        mb_err_t st = mb_port_on_tcp_data(fp->mb, fp->tcp_rx, (uint16_t)n, &taken);
        if (st == MB_EIO)
        {
            /* Not Modbus TCP: close the connection. */
            fp->tcp_dropped_connections++;
            fp->tcp_rx_len = 0;
            mb_port_on_tcp_reset(fp->mb);
            return;
        }
        if (st != MB_OK)
        {
            return;
        }
        TEST_ASSERT_TRUE(taken <= n);
        memmove(fp->tcp_rx, &fp->tcp_rx[taken], fp->tcp_rx_len - taken);
        fp->tcp_rx_len -= taken;
        if (taken < n)
        {
            return; /* a request waits for its response */
        }
    }
}

void fake_tcp_request(fake_port_t *fp, const uint8_t *adu, size_t len)
{
    TEST_ASSERT_TRUE(fp->tcp_rx_len + len <= sizeof(fp->tcp_rx));
    memcpy(&fp->tcp_rx[fp->tcp_rx_len], adu, len);
    fp->tcp_rx_len += len;
    fake_tcp_feed(fp);
}

void fake_tcp_reset(fake_port_t *fp)
{
    fp->tcp_rx_len = 0;
    mb_port_on_tcp_reset(fp->mb);
}
