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

#if MB_FUNC_OTHER_REP_SLAVEID_ENABLED

mb_err_t mb_set_slave_id(mb_t *mb, uint8_t slave_id, bool is_running, const uint8_t *additional,
                         uint16_t additional_len)
{
    if (mb == NULL || (additional == NULL && additional_len > 0))
    {
        return MB_EINVAL;
    }
    /* slave id and run indicator come first */
    if ((uint32_t)additional_len + 2 > MB_FUNC_OTHER_REP_SLAVEID_BUF)
    {
        return MB_ENORES;
    }
    uint16_t len = 0;
    mb->slave_id[len++] = slave_id;
    mb->slave_id[len++] = (uint8_t)(is_running ? 0xFF : 0x00);
    if (additional_len > 0)
    {
        memcpy(&mb->slave_id[len], additional, additional_len);
        len = (uint16_t)(len + additional_len);
    }
    mb->slave_id_len = len;
    return MB_OK;
}

/* Response: fc, bytes(1), slave id, run indicator, additional data */
mb_exception_t mb_func_report_slave_id(mb_t *mb, const mb_request_t *req, uint8_t *pdu,
                                       uint16_t *len)
{
    if (req->broadcast)
    {
        return MB_EX_ILLEGAL_FUNCTION; /* a read by broadcast has no one to answer to */
    }
    pdu[MB_PDU_DATA_OFF] = (uint8_t)mb->slave_id_len;
    memcpy(&pdu[MB_PDU_DATA_OFF + 1], mb->slave_id, mb->slave_id_len);
    *len = (uint16_t)(MB_PDU_DATA_OFF + 1 + mb->slave_id_len);
    return MB_EX_NONE;
}

#else

mb_err_t mb_set_slave_id(mb_t *mb, uint8_t slave_id, bool is_running, const uint8_t *additional,
                         uint16_t additional_len)
{
    (void)mb;
    (void)slave_id;
    (void)is_running;
    (void)additional;
    (void)additional_len;
    return MB_EINVAL;
}

#endif
