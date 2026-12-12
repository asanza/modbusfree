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

#include <string.h>

#if MB_TCP_ENABLED

#define TCP (mb->io.tcp)

/* MBAP header: transaction id, protocol id, length, unit id. The length
 * counts the unit id and the PDU. */
#define MBAP_TID 0
#define MBAP_PID 2
#define MBAP_LEN 4
#define MBAP_UID 6
#define MBAP_SIZE 7
#define MBAP_PROTOCOL_ID 0
#define MBAP_LEN_MIN (1 + MB_PDU_SIZE_MIN)
/* Longer is not Modbus. Up to this, an ADU that does not fit the buffer
 * (MB_PDU_SIZE_MAX below the protocol's) is answered with exception 03. */
#define MBAP_LEN_MAX (1 + MB_PDU_SIZE_PROTOCOL_MAX)

static mb_err_t tcp_init(mb_t *mb, const mb_config_t *config)
{
    uint16_t tcp_port = config->tcp_port != 0 ? config->tcp_port : MB_TCP_PORT_DEFAULT;
    return mb->port->tcp_init(mb->port_ctx, tcp_port) ? MB_OK : MB_EPORTERR;
}

static void tcp_start(mb_t *mb)
{
    mb_enter_critical(mb);
    TCP.hold = MB_HOLD_NONE;
    TCP.interrupted = false;
    TCP.pos = 0;
    mb_exit_critical(mb);
}

static void tcp_stop(mb_t *mb)
{
    if (mb->port->tcp_disable != NULL)
    {
        mb->port->tcp_disable(mb->port_ctx);
    }
}

static void tcp_close(mb_t *mb)
{
    if (mb->port->tcp_close != NULL)
    {
        mb->port->tcp_close(mb->port_ctx);
    }
}

static uint16_t adu_size(const mb_t *mb)
{
    return (uint16_t)(MBAP_UID + mb_get_u16(&TCP.buf[MBAP_LEN]));
}

mb_err_t mb_port_on_tcp_data(mb_t *mb, const uint8_t *data, uint16_t len, uint16_t *taken)
{
    if (taken != NULL)
    {
        *taken = 0;
    }
    if (mb == NULL || taken == NULL || (data == NULL && len != 0))
    {
        return MB_EINVAL;
    }
    if (mb->state != MB_STATE_ENABLED || mb->transport != &mb_tcp_transport)
    {
        return MB_EILLSTATE;
    }

    mb_enter_critical(mb);
    bool free = TCP.hold == MB_HOLD_NONE;
    mb_exit_critical(mb);
    if (!free)
    {
        return MB_OK; /* a request waits for its response: keep the data */
    }

    /* The buffer is ours until the ADU is complete. */
    uint16_t n = 0;
    while (n < len)
    {
        uint16_t pos = TCP.pos;
        uint16_t want =
            pos < MBAP_SIZE ? (uint16_t)(MBAP_SIZE - pos) : (uint16_t)(adu_size(mb) - pos);
        uint16_t chunk = (uint16_t)(len - n) < want ? (uint16_t)(len - n) : want;
        /* What does not fit the buffer is counted but not stored. */
        if (pos < sizeof(TCP.buf))
        {
            uint16_t room = (uint16_t)(sizeof(TCP.buf) - pos);
            memcpy(&TCP.buf[pos], &data[n], (size_t)(chunk < room ? chunk : room));
        }
        n = (uint16_t)(n + chunk);
        pos = (uint16_t)(pos + chunk);
        TCP.pos = pos;

        if (pos == MBAP_SIZE)
        {
            /* Check the header before taking the rest of the ADU. */
            uint16_t mbap_len = mb_get_u16(&TCP.buf[MBAP_LEN]);
            if (mb_get_u16(&TCP.buf[MBAP_PID]) != MBAP_PROTOCOL_ID || mbap_len < MBAP_LEN_MIN ||
                mbap_len > MBAP_LEN_MAX)
            {
                TCP.pos = 0;
                *taken = n;
                MB_COUNT_LOCKED(mb, bus_errors);
                return MB_EIO;
            }
            if (adu_size(mb) > sizeof(TCP.buf))
            {
                MB_COUNT_LOCKED(mb, overruns);
            }
        }
        if (pos > MBAP_SIZE - 1 && pos == adu_size(mb))
        {
            /* Complete: hold it for mb_poll(), and take nothing more. */
            *taken = n;
            mb_enter_critical(mb);
            TCP.hold = MB_HOLD_WAITING;
            TCP.interrupted = false;
            MB_COUNT(mb, bus_messages);
            mb_exit_critical(mb);
            if (!mb_port_post_event(mb, MB_EV_FRAME_RECEIVED))
            {
                mb_enter_critical(mb);
                if (TCP.hold == MB_HOLD_WAITING)
                {
                    TCP.hold = MB_HOLD_NONE;
                    TCP.pos = 0;
                    MB_COUNT(mb, cancelled);
                }
                mb_exit_critical(mb);
            }
            return MB_OK;
        }
    }
    *taken = n;
    return MB_OK;
}

void mb_port_on_tcp_reset(mb_t *mb)
{
    if (mb == NULL || mb->transport != &mb_tcp_transport)
    {
        return;
    }
    mb_enter_critical(mb);
    switch (TCP.hold)
    {
    case MB_HOLD_NONE:
        TCP.pos = 0;
        break;
    case MB_HOLD_WAITING:
        TCP.hold = MB_HOLD_NONE;
        TCP.pos = 0;
        MB_COUNT(mb, cancelled);
        break;
    default:
        /* Executing: the response has no one to go to. */
        TCP.interrupted = true;
        break;
    }
    mb_exit_critical(mb);
}

static mb_rx_t tcp_receive(mb_t *mb, uint8_t *unit, uint8_t **pdu, uint16_t *len)
{
    mb_enter_critical(mb);
    bool claimed = TCP.hold == MB_HOLD_WAITING;
    if (claimed)
    {
        TCP.hold = MB_HOLD_EXECUTING;
    }
    mb_exit_critical(mb);
    if (!claimed)
    {
        return MB_RX_NONE;
    }
    *unit = TCP.buf[MBAP_UID];
    *pdu = &TCP.buf[MBAP_SIZE];
    if (TCP.pos > sizeof(TCP.buf))
    {
        /* Too long for the buffer: only the function code is kept. */
        TCP.buf[MBAP_SIZE + 1] = (uint8_t)MB_EX_ILLEGAL_DATA_VALUE;
        *len = 2;
        return MB_RX_REJECT;
    }
    *len = (uint16_t)(TCP.pos - MBAP_SIZE);
    return MB_RX_REQUEST;
}

static void tcp_release(mb_t *mb)
{
    mb_enter_critical(mb);
    TCP.hold = MB_HOLD_NONE;
    TCP.interrupted = false;
    TCP.pos = 0;
    mb_exit_critical(mb);
}

static mb_err_t tcp_send(mb_t *mb, uint8_t *pdu, uint16_t len)
{
    mb_err_t status = MB_OK;

    /* The response replaces the request in the buffer, so the transaction
     * id, protocol id and unit id are already in place. */
    (void)pdu;
    MB_ASSERT(pdu == &TCP.buf[MBAP_SIZE] && len <= MB_PDU_SIZE_MAX);
    mb_enter_critical(mb);
    bool interrupted = TCP.interrupted;
    mb_exit_critical(mb);
    if (interrupted)
    {
        MB_COUNT_LOCKED(mb, dropped);
        MB_COUNT_LOCKED(mb, no_responses);
        status = MB_EIO;
    }
    else
    {
        uint16_t mbap_len = (uint16_t)(len + 1);
        TCP.buf[MBAP_LEN] = (uint8_t)(mbap_len >> 8);
        TCP.buf[MBAP_LEN + 1] = (uint8_t)(mbap_len & 0xFF);
        if (!mb->port->tcp_send(mb->port_ctx, TCP.buf, (uint16_t)(len + MBAP_SIZE)))
        {
            status = MB_EIO;
        }
    }
    /* Only now may the next request overwrite the buffer. */
    tcp_release(mb);
    return status;
}

const mb_transport_t mb_tcp_transport = {
    .init = tcp_init,
    .start = tcp_start,
    .stop = tcp_stop,
    .close = tcp_close,
    .receive = tcp_receive,
    .send = tcp_send,
    .release = tcp_release,
};

#endif
