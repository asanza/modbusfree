/*
 * modbusfree: Modbus RTU/ASCII/TCP server stack for embedded systems.
 *
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0 AND BSD-3-Clause
 *
 * Licensed under the Apache License, Version 2.0 (see LICENSE). This file is
 * derived from FreeModbus, whose code remains under the following notice:
 *
 * FreeModbus Libary: A portable Modbus implementation for Modbus ASCII/RTU.
 * Copyright (c) 2006-2018 Christian Walter <cwalter@embedded-solutions.at>
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. The name of the author may not be used to endorse or promote products
 *    derived from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */

#include "mb_crc.h"
#include "mb_internal.h"

#if MB_RTU_ENABLED

#define RTU_SIZE_MIN 4   /* address + function code + CRC */
#define RTU_SIZE_MAX 256 /* address + 253 byte PDU + CRC */
#define RTU_SIZE_CRC 2
#define RTU_ADDR_OFF 0
#define RTU_PDU_OFF 1

#if RTU_SIZE_MAX > MB_SER_BUF_SIZE
#error "serial buffer too small for RTU"
#endif

enum
{
    RX_INIT,  /* waiting for t3.5 of silence after start-up */
    RX_IDLE,  /* waiting for a frame */
    RX_RCV,   /* receiving a frame */
    RX_ERROR, /* frame too long: wait for its end */
};

enum
{
    TX_IDLE,
    TX_XMIT
};

static mb_err_t rtu_init(mb_t *mb, const mb_config_t *config)
{
    uint32_t t35_50us;

    if (config->baud_rate > 19200)
    {
        /* Fixed inter-frame delay of 1750us above 19200 baud. */
        t35_50us = 35;
    }
    else
    {
        /* One character is 11 bits, so 3.5 characters in 50us ticks are
         * 3.5 * 11 * 20000 / baud = 7 * 220000 / (2 * baud). */
        t35_50us = (7U * 220000U) / (2U * config->baud_rate);
        if (t35_50us > UINT16_MAX)
        {
            return MB_EINVAL;
        }
    }

    mb_err_t status = MB_OK;
    uint8_t stop_bits = config->stop_bits != 0 ? config->stop_bits : 1;
    mb_enter_critical(mb);
    if (!mb->port->serial_init(mb->port_ctx, config->baud_rate, 8, config->parity, stop_bits) ||
        !mb->port->timer_init(mb->port_ctx, (uint16_t)t35_50us))
    {
        status = MB_EPORTERR;
    }
    mb_exit_critical(mb);
    return status;
}

static void rtu_start(mb_t *mb)
{
    mb_enter_critical(mb);
    /* Wait for t3.5 of silence before accepting a frame, so start-up does
     * not happen in the middle of a frame on the bus. */
    mb->ser.rx_state = RX_INIT;
    mb->ser.tx_state = TX_IDLE;
    mb->ser.rx_hold = MB_HOLD_NONE;
    mb->port->serial_enable(mb->port_ctx, true, false);
    mb->port->timer_enable(mb->port_ctx);
    mb_exit_critical(mb);
}

static void rtu_stop(mb_t *mb)
{
    mb_enter_critical(mb);
    mb->port->serial_enable(mb->port_ctx, false, false);
    mb->port->timer_disable(mb->port_ctx);
    mb_exit_critical(mb);
}

static void rtu_close(mb_t *mb)
{
    if (mb->port->serial_close != NULL)
    {
        mb->port->serial_close(mb->port_ctx);
    }
    if (mb->port->timer_close != NULL)
    {
        mb->port->timer_close(mb->port_ctx);
    }
}

static mb_err_t rtu_receive(mb_t *mb, uint8_t *address, uint8_t **pdu, uint16_t *len)
{
    mb_err_t status = MB_OK;

    mb_enter_critical(mb);
    uint16_t pos = mb->ser.rx_pos;
    MB_ASSERT(pos <= RTU_SIZE_MAX);
    if (pos >= RTU_SIZE_MIN && mb_crc16(mb->ser.buf, pos) == 0)
    {
        *address = mb->ser.buf[RTU_ADDR_OFF];
        *len = (uint16_t)(pos - RTU_PDU_OFF - RTU_SIZE_CRC);
        *pdu = &mb->ser.buf[RTU_PDU_OFF];
    }
    else
    {
        status = MB_EIO;
    }
    mb_exit_critical(mb);
    return status;
}

static mb_err_t rtu_send(mb_t *mb, uint8_t address, uint8_t *pdu, uint16_t len)
{
    mb_err_t status = MB_OK;

    /* The PDU is in place in the receive buffer, after the address. */
    (void)pdu;
    MB_ASSERT(pdu == &mb->ser.buf[RTU_PDU_OFF] && len <= MB_PDU_SIZE_MAX);
    mb_enter_critical(mb);
    /* If the master has started talking again we were too slow: drop the
     * response. Either way the receive buffer is free again. */
    bool interrupted = mb->ser.rx_hold == MB_HOLD_INTERRUPTED;
    mb->ser.rx_hold = MB_HOLD_NONE;
    if (!interrupted && mb->ser.rx_state == RX_IDLE)
    {
        uint8_t *buf = mb->ser.buf;
        uint16_t count = (uint16_t)(len + 1);
        buf[RTU_ADDR_OFF] = address;
        uint16_t crc = mb_crc16(buf, count);
        buf[count++] = (uint8_t)(crc & 0xFF);
        buf[count++] = (uint8_t)(crc >> 8);

        mb->ser.tx_state = TX_XMIT;
        mb->port->serial_enable(mb->port_ctx, false, true);
        if (mb->port->serial_send != NULL)
        {
            /* Buffered: the whole frame at once, done in rtu_on_tx_done. */
            mb->ser.tx_count = 0;
            if (!mb->port->serial_send(mb->port_ctx, buf, count))
            {
                mb->ser.tx_state = TX_IDLE;
                mb->port->serial_enable(mb->port_ctx, true, false);
                status = MB_EIO;
            }
        }
        else
        {
            mb->ser.tx_cur = buf;
            mb->ser.tx_count = count;
        }
    }
    else
    {
        status = MB_EIO;
    }
    mb_exit_critical(mb);
    return status;
}

static void rtu_release(mb_t *mb)
{
    mb_enter_critical(mb);
    mb->ser.rx_hold = MB_HOLD_NONE;
    mb_exit_critical(mb);
}

static void rtu_rx_byte(mb_t *mb, uint8_t byte)
{
    if (mb->ser.rx_hold != MB_HOLD_NONE)
    {
        /* A request waits in the buffer: do not overwrite it. Note that the
         * master is talking, and drop characters until t3.5 of silence. */
        mb->ser.rx_hold = MB_HOLD_INTERRUPTED;
        mb->ser.rx_state = RX_ERROR;
        return;
    }
    switch (mb->ser.rx_state)
    {
    case RX_INIT:
    case RX_ERROR:
        /* Wait until the bus has been silent for t3.5. */
        break;

    case RX_IDLE:
        mb->ser.rx_pos = 0;
        mb->ser.buf[mb->ser.rx_pos++] = byte;
        mb->ser.rx_state = RX_RCV;
        break;

    case RX_RCV:
    default:
        if (mb->ser.rx_pos < RTU_SIZE_MAX)
        {
            mb->ser.buf[mb->ser.rx_pos++] = byte;
        }
        else
        {
            mb->ser.rx_state = RX_ERROR;
        }
        break;
    }
}

static bool rtu_on_timer(mb_t *mb);

static bool rtu_on_rx_bytes(mb_t *mb, const uint8_t *data, uint16_t len, bool end_of_frame)
{
    MB_ASSERT(mb->ser.tx_state == TX_IDLE);

    for (uint16_t i = 0; i < len; i++)
    {
        rtu_rx_byte(mb, data[i]);
    }
    if (end_of_frame)
    {
        /* The port has seen the end of the frame: same as t3.5 expiring. */
        return rtu_on_timer(mb);
    }
    /* Every character restarts t3.5. */
    mb->port->timer_enable(mb->port_ctx);
    return false;
}

static bool rtu_on_tx_empty(mb_t *mb)
{
    bool need_poll = false;

    MB_ASSERT(mb->ser.rx_state == RX_IDLE);

    switch (mb->ser.tx_state)
    {
    case TX_IDLE:
        /* Nothing to send (or the last character of a frame has left the
         * UART with MB_RTU_TX_COMPLETE_EMPTY): back to receiving. */
        mb->port->serial_enable(mb->port_ctx, true, false);
        break;

    case TX_XMIT:
    default:
        if (mb->ser.tx_count != 0)
        {
            (void)mb->port->serial_put_byte(mb->port_ctx, *mb->ser.tx_cur);
            mb->ser.tx_cur++;
            mb->ser.tx_count--;
        }
        else
        {
            need_poll = mb_port_post_event(mb, MB_EV_FRAME_SENT);
#if !MB_RTU_TX_COMPLETE_EMPTY
            /* Disable the transmitter to prevent another empty interrupt. */
            mb->port->serial_enable(mb->port_ctx, true, false);
#endif
            mb->ser.tx_state = TX_IDLE;
        }
        break;
    }
    return need_poll;
}

static bool rtu_on_tx_done(mb_t *mb)
{
    if (mb->ser.tx_state != TX_XMIT)
    {
        return false;
    }
    mb->ser.tx_state = TX_IDLE;
    mb->port->serial_enable(mb->port_ctx, true, false);
    return mb_port_post_event(mb, MB_EV_FRAME_SENT);
}

static bool rtu_on_timer(mb_t *mb)
{
    bool need_poll = false;

    switch (mb->ser.rx_state)
    {
    case RX_INIT:
        /* Start-up finished. */
        need_poll = mb_port_post_event(mb, MB_EV_READY);
        break;

    case RX_RCV:
        /* t3.5 after the last character: the frame is complete. Hold it
         * until it has been answered or dropped. */
        mb->ser.rx_hold = MB_HOLD_REQUEST;
        need_poll = mb_port_post_event(mb, MB_EV_FRAME_RECEIVED);
        break;

    case RX_ERROR:
    default:
        /* Oversized frame finished, or a late timer interrupt. */
        break;
    }
    mb->port->timer_disable(mb->port_ctx);
    mb->ser.rx_state = RX_IDLE;
    return need_poll;
}

const mb_transport_t mb_rtu_transport = {
    .init = rtu_init,
    .start = rtu_start,
    .stop = rtu_stop,
    .close = rtu_close,
    .receive = rtu_receive,
    .send = rtu_send,
    .release = rtu_release,
    .on_rx_bytes = rtu_on_rx_bytes,
    .on_tx_empty = rtu_on_tx_empty,
    .on_tx_done = rtu_on_tx_done,
    .on_timer = rtu_on_timer,
};

#endif
