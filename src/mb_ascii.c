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

#include "mb_internal.h"

#if MB_ASCII_ENABLED

#define ASCII_START ':'
#define ASCII_CR '\r'
#define ASCII_LF '\n'
#define ASCII_SIZE_MIN 3 /* address + function code + LRC */
#define ASCII_SIZE_MAX (1 + MB_PDU_SIZE_MAX + 1)
#define ASCII_ADDR_OFF 0
#define ASCII_PDU_OFF 1
#define ASCII_SIZE_LRC 1

#if ASCII_SIZE_MAX + 1 > MB_SER_BUF_SIZE
#error "serial buffer too small for ASCII"
#endif

enum
{
    RX_IDLE,    /* waiting for ':' */
    RX_RCV,     /* receiving hex characters */
    RX_WAIT_EOF /* CR received, waiting for LF */
};

enum
{
    TX_IDLE,
    TX_START, /* send ':' */
    TX_DATA,  /* send address, PDU and LRC as hex */
    TX_END,   /* send LF (CR is sent at the end of TX_DATA) */
    TX_NOTIFY /* last character handed to the UART */
};

enum
{
    NIBBLE_HIGH,
    NIBBLE_LOW
};

#define INVALID_CHAR 0xFF

static uint8_t char_to_bin(uint8_t c)
{
    if (c >= '0' && c <= '9')
    {
        return (uint8_t)(c - '0');
    }
    if (c >= 'A' && c <= 'F')
    {
        return (uint8_t)(c - 'A' + 10);
    }
    if (c >= 'a' && c <= 'f')
    {
        return (uint8_t)(c - 'a' + 10);
    }
    return INVALID_CHAR;
}

static uint8_t bin_to_char(uint8_t nibble)
{
    static const char hex[] = "0123456789ABCDEF";
    return (uint8_t)hex[nibble & 0x0F];
}

static uint8_t lrc(const uint8_t *data, uint16_t len)
{
    uint8_t sum = 0;
    while (len-- > 0)
    {
        sum = (uint8_t)(sum + *data++);
    }
    return (uint8_t)(-sum);
}

static mb_err_t ascii_init(mb_t *mb, const mb_config_t *config)
{
    mb_err_t status = MB_OK;
    uint8_t stop_bits = config->stop_bits != 0 ? config->stop_bits : 1;

    mb_enter_critical(mb);
    if (!mb->port->serial_init(mb->port_ctx, config->baud_rate, 7, config->parity, stop_bits) ||
        !mb->port->timer_init(mb->port_ctx, (uint16_t)(MB_ASCII_TIMEOUT_SEC * 20000UL)))
    {
        status = MB_EPORTERR;
    }
    mb_exit_critical(mb);
    return status;
}

static void ascii_start(mb_t *mb)
{
    mb_enter_critical(mb);
    mb->ser.rx_state = RX_IDLE;
    mb->ser.tx_state = TX_IDLE;
    mb->port->serial_enable(mb->port_ctx, true, false);
    mb_exit_critical(mb);
    (void)mb_port_post_event(mb, MB_EV_READY);
}

static void ascii_stop(mb_t *mb)
{
    mb_enter_critical(mb);
    mb->port->serial_enable(mb->port_ctx, false, false);
    mb->port->timer_disable(mb->port_ctx);
    mb_exit_critical(mb);
}

static void ascii_close(mb_t *mb)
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

static mb_err_t ascii_receive(mb_t *mb, uint8_t *address, uint8_t **pdu, uint16_t *len)
{
    mb_err_t status = MB_OK;

    mb_enter_critical(mb);
    uint16_t pos = mb->ser.rx_pos;
    if (pos >= ASCII_SIZE_MIN && pos <= ASCII_SIZE_MAX && lrc(mb->ser.buf, pos) == 0)
    {
        *address = mb->ser.buf[ASCII_ADDR_OFF];
        *len = (uint16_t)(pos - ASCII_PDU_OFF - ASCII_SIZE_LRC);
        *pdu = &mb->ser.buf[ASCII_PDU_OFF];
    }
    else
    {
        status = MB_EIO;
    }
    mb_exit_critical(mb);
    return status;
}

static mb_err_t ascii_send(mb_t *mb, uint8_t address, uint8_t *pdu, uint16_t len)
{
    mb_err_t status = MB_OK;

    /* The PDU is in place in the receive buffer, after the address. */
    (void)pdu;
    MB_ASSERT(pdu == &mb->ser.buf[ASCII_PDU_OFF] && len <= MB_PDU_SIZE_MAX);
    mb_enter_critical(mb);
    if (mb->ser.rx_state == RX_IDLE)
    {
        uint8_t *buf = mb->ser.buf;
        uint16_t count = (uint16_t)(len + 1);
        buf[ASCII_ADDR_OFF] = address;
        uint8_t sum = lrc(buf, count);
        buf[count++] = sum;

        mb->ser.tx_cur = buf;
        mb->ser.tx_count = count;
        mb->ser.tx_state = TX_START;
        mb->port->serial_enable(mb->port_ctx, false, true);
    }
    else
    {
        status = MB_EIO;
    }
    mb_exit_critical(mb);
    return status;
}

/* Drops the frame being received and waits for the next ':'. */
static void ascii_abort_frame(mb_t *mb)
{
    mb->ser.rx_state = RX_IDLE;
    mb->port->timer_disable(mb->port_ctx);
}

static void ascii_begin_frame(mb_t *mb)
{
    mb->ser.rx_pos = 0;
    mb->ser.nibble = NIBBLE_HIGH;
    mb->ser.rx_state = RX_RCV;
    mb->port->timer_enable(mb->port_ctx);
}

static bool ascii_on_rx(mb_t *mb)
{
    bool need_poll = false;
    uint8_t byte = 0;

    MB_ASSERT(mb->ser.tx_state == TX_IDLE);

    (void)mb->port->serial_get_byte(mb->port_ctx, &byte);

    switch (mb->ser.rx_state)
    {
    case RX_RCV:
        if (byte == ASCII_START)
        {
            /* A new frame starts: drop the current one. */
            ascii_begin_frame(mb);
        }
        else if (byte == ASCII_CR)
        {
            mb->port->timer_enable(mb->port_ctx);
            mb->ser.rx_state = RX_WAIT_EOF;
        }
        else
        {
            uint8_t value = char_to_bin(byte);
            uint16_t pos = mb->ser.rx_pos;
            if (value == INVALID_CHAR)
            {
                ascii_abort_frame(mb);
            }
            else if (mb->ser.nibble == NIBBLE_HIGH)
            {
                if (pos < MB_SER_BUF_SIZE)
                {
                    mb->ser.buf[pos] = (uint8_t)(value << 4);
                    mb->ser.nibble = NIBBLE_LOW;
                    mb->port->timer_enable(mb->port_ctx);
                }
                else
                {
                    ascii_abort_frame(mb);
                }
            }
            else
            {
                mb->ser.buf[pos] = (uint8_t)(mb->ser.buf[pos] | value);
                mb->ser.rx_pos = (uint16_t)(pos + 1);
                mb->ser.nibble = NIBBLE_HIGH;
                mb->port->timer_enable(mb->port_ctx);
            }
        }
        break;

    case RX_WAIT_EOF:
        if (byte == ASCII_LF)
        {
            mb->port->timer_disable(mb->port_ctx);
            mb->ser.rx_state = RX_IDLE;
            need_poll = mb_port_post_event(mb, MB_EV_FRAME_RECEIVED);
        }
        else if (byte == ASCII_START)
        {
            ascii_begin_frame(mb);
        }
        else
        {
            ascii_abort_frame(mb);
        }
        break;

    case RX_IDLE:
    default:
        if (byte == ASCII_START)
        {
            ascii_begin_frame(mb);
        }
        break;
    }
    return need_poll;
}

static bool ascii_on_tx_empty(mb_t *mb)
{
    bool need_poll = false;

    MB_ASSERT(mb->ser.rx_state == RX_IDLE);

    switch (mb->ser.tx_state)
    {
    case TX_START:
        (void)mb->port->serial_put_byte(mb->port_ctx, ASCII_START);
        mb->ser.tx_state = TX_DATA;
        mb->ser.nibble = NIBBLE_HIGH;
        break;

    case TX_DATA:
        if (mb->ser.tx_count > 0)
        {
            if (mb->ser.nibble == NIBBLE_HIGH)
            {
                (void)mb->port->serial_put_byte(mb->port_ctx,
                                                bin_to_char((uint8_t)(*mb->ser.tx_cur >> 4)));
                mb->ser.nibble = NIBBLE_LOW;
            }
            else
            {
                (void)mb->port->serial_put_byte(mb->port_ctx, bin_to_char(*mb->ser.tx_cur));
                mb->ser.tx_cur++;
                mb->ser.tx_count--;
                mb->ser.nibble = NIBBLE_HIGH;
            }
        }
        else
        {
            (void)mb->port->serial_put_byte(mb->port_ctx, ASCII_CR);
            mb->ser.tx_state = TX_END;
        }
        break;

    case TX_END:
        (void)mb->port->serial_put_byte(mb->port_ctx, ASCII_LF);
        mb->ser.tx_state = TX_NOTIFY;
        break;

    case TX_NOTIFY:
        mb->ser.tx_state = TX_IDLE;
        need_poll = mb_port_post_event(mb, MB_EV_FRAME_SENT);
        mb->port->serial_enable(mb->port_ctx, true, false);
        break;

    case TX_IDLE:
    default:
        mb->port->serial_enable(mb->port_ctx, true, false);
        break;
    }
    return need_poll;
}

static bool ascii_on_timer(mb_t *mb)
{
    /* Character timeout: drop the partial frame. Ignore late expiries. */
    mb->ser.rx_state = RX_IDLE;
    mb->port->timer_disable(mb->port_ctx);
    return false;
}

const mb_transport_t mb_ascii_transport = {
    .init = ascii_init,
    .start = ascii_start,
    .stop = ascii_stop,
    .close = ascii_close,
    .receive = ascii_receive,
    .send = ascii_send,
    .on_rx = ascii_on_rx,
    .on_tx_empty = ascii_on_tx_empty,
    .on_timer = ascii_on_timer,
};

#endif
