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

#if MB_TCP_ENABLED

/* MBAP header: transaction id, protocol id, length, unit id. */
#define MBAP_TID 0
#define MBAP_PID 2
#define MBAP_LEN 4
#define MBAP_UID 6
#define MBAP_SIZE 7
#define MBAP_PROTOCOL_ID 0

static mb_err_t tcp_init(mb_t *mb, const mb_config_t *config)
{
    uint16_t tcp_port = config->tcp_port != 0 ? config->tcp_port : MB_TCP_PORT_DEFAULT;
    return mb->port->tcp_init(mb->port_ctx, tcp_port) ? MB_OK : MB_EPORTERR;
}

static void tcp_start(mb_t *mb)
{
    (void)mb;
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

static mb_err_t tcp_receive(mb_t *mb, uint8_t *address, uint8_t **pdu, uint16_t *len)
{
    uint8_t *adu = NULL;
    uint16_t adu_len = 0;

    if (!mb->port->tcp_get_request(mb->port_ctx, &adu, &adu_len) || adu == NULL)
    {
        return MB_EIO;
    }
    /* Header plus at least a function code, and a PDU that fits. */
    if (adu_len < MBAP_SIZE + MB_PDU_SIZE_MIN || adu_len > MBAP_SIZE + MB_PDU_SIZE_MAX)
    {
        return MB_EIO;
    }
    if (mb_get_u16(&adu[MBAP_PID]) != MBAP_PROTOCOL_ID)
    {
        return MB_EIO;
    }
    /* The length field counts the unit id and the PDU. */
    if (mb_get_u16(&adu[MBAP_LEN]) != adu_len - (MBAP_SIZE - 1))
    {
        return MB_EIO;
    }

    *pdu = &adu[MBAP_SIZE];
    *len = (uint16_t)(adu_len - MBAP_SIZE);
    /* TCP has no slave address: answer every unit id. */
    *address = MB_TCP_PSEUDO_ADDRESS;
    return MB_OK;
}

static mb_err_t tcp_send(mb_t *mb, uint8_t address, uint8_t *pdu, uint16_t len)
{
    (void)address;
    MB_ASSERT(len <= MB_PDU_SIZE_MAX);

    /* The response replaces the request in the port's buffer, so the
     * transaction id, protocol id and unit id are already in place. */
    uint8_t *adu = pdu - MBAP_SIZE;
    uint16_t mbap_len = (uint16_t)(len + 1);
    adu[MBAP_LEN] = (uint8_t)(mbap_len >> 8);
    adu[MBAP_LEN + 1] = (uint8_t)(mbap_len & 0xFF);

    if (!mb->port->tcp_send_response(mb->port_ctx, adu, (uint16_t)(len + MBAP_SIZE)))
    {
        return MB_EIO;
    }
    return MB_OK;
}

/* No interrupt hooks: the TCP port posts MB_EV_FRAME_RECEIVED itself. */
const mb_transport_t mb_tcp_transport = {
    .init = tcp_init,
    .start = tcp_start,
    .stop = tcp_stop,
    .close = tcp_close,
    .receive = tcp_receive,
    .send = tcp_send,
};

#endif
