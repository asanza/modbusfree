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

/* FC01 Read Coils: fc, address(2), count(2) */
#define READ_ADDR_OFF (MB_PDU_DATA_OFF)
#define READ_COUNT_OFF (MB_PDU_DATA_OFF + 2)
#define READ_SIZE 4
#define READ_COUNT_MAX MB_READ_BITS_MAX

/* FC05 Write Single Coil: fc, address(2), value(2) = 0xFF00 or 0x0000 */
#define WRITE_ADDR_OFF (MB_PDU_DATA_OFF)
#define WRITE_VALUE_OFF (MB_PDU_DATA_OFF + 2)
#define WRITE_SIZE 4

/* FC15 Write Multiple Coils: fc, address(2), count(2), bytes(1), values */
#define WRITE_MUL_ADDR_OFF (MB_PDU_DATA_OFF)
#define WRITE_MUL_COUNT_OFF (MB_PDU_DATA_OFF + 2)
#define WRITE_MUL_BYTES_OFF (MB_PDU_DATA_OFF + 4)
#define WRITE_MUL_VALUES_OFF (MB_PDU_DATA_OFF + 5)
#define WRITE_MUL_SIZE_MIN 5
#define WRITE_MUL_COUNT_MAX 0x07B0

/* Response of FC01: fc, bytes(1), packed coils */
#define RSP_BYTES_OFF (MB_PDU_DATA_OFF)
#define RSP_VALUES_OFF (MB_PDU_DATA_OFF + 1)

#if MB_FUNC_READ_COILS_ENABLED || MB_FUNC_WRITE_COIL_ENABLED || MB_FUNC_WRITE_MULTIPLE_COILS_ENABLED
static mb_exception_t coils_access(mb_t *mb, const mb_request_t *req, mb_reg_mode_t mode,
                                   uint16_t address, uint16_t count, uint8_t *buf)
{
    mb_request_t access = *req;
    access.table = MB_TABLE_COILS;
    access.mode = mode;
    access.address = (uint16_t)(address + 1);
    access.count = count;
    mb_exception_t exception = mb_authorize(mb, &access);
    return exception != MB_EX_NONE ? exception : mb_access(mb, &access, buf);
}
#endif

#if MB_FUNC_READ_COILS_ENABLED
mb_exception_t mb_func_read_coils(mb_t *mb, const mb_request_t *req, uint8_t *pdu, uint16_t *len)
{
    /* A read by broadcast has no one to answer to. */
    if (mb_data_callback(mb, MB_TABLE_COILS) == NULL || req->broadcast)
    {
        return MB_EX_ILLEGAL_FUNCTION;
    }
    if (*len != MB_PDU_SIZE_MIN + READ_SIZE)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    uint16_t address = mb_get_u16(&pdu[READ_ADDR_OFF]);
    uint16_t count = mb_get_u16(&pdu[READ_COUNT_OFF]);
    if (count < 1 || count > READ_COUNT_MAX)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    if (!mb_address_range_ok(address, count))
    {
        return MB_EX_ILLEGAL_DATA_ADDRESS;
    }
    uint8_t bytes = (uint8_t)((count + 7) / 8);
    mb_exception_t exception =
        coils_access(mb, req, MB_REG_READ, address, count, &pdu[RSP_VALUES_OFF]);
    if (exception != MB_EX_NONE)
    {
        return exception;
    }
    pdu[RSP_BYTES_OFF] = bytes;
    *len = (uint16_t)(RSP_VALUES_OFF + bytes);
    return MB_EX_NONE;
}
#endif

#if MB_FUNC_WRITE_COIL_ENABLED
mb_exception_t mb_func_write_coil(mb_t *mb, const mb_request_t *req, uint8_t *pdu, uint16_t *len)
{
    if (mb_data_callback(mb, MB_TABLE_COILS) == NULL)
    {
        return MB_EX_ILLEGAL_FUNCTION;
    }
    if (*len != MB_PDU_SIZE_MIN + WRITE_SIZE)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    uint16_t address = mb_get_u16(&pdu[WRITE_ADDR_OFF]);
    uint8_t hi = pdu[WRITE_VALUE_OFF];
    uint8_t lo = pdu[WRITE_VALUE_OFF + 1];
    if (lo != 0x00 || (hi != 0xFF && hi != 0x00))
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    if (!mb_address_range_ok(address, 1))
    {
        return MB_EX_ILLEGAL_DATA_ADDRESS;
    }
    uint8_t buf[2] = {(uint8_t)(hi == 0xFF ? 1 : 0), 0};
    /* The response echoes the request. */
    return coils_access(mb, req, MB_REG_WRITE, address, 1, buf);
}
#endif

#if MB_FUNC_WRITE_MULTIPLE_COILS_ENABLED
mb_exception_t mb_func_write_multiple_coils(mb_t *mb, const mb_request_t *req, uint8_t *pdu,
                                            uint16_t *len)
{
    if (mb_data_callback(mb, MB_TABLE_COILS) == NULL)
    {
        return MB_EX_ILLEGAL_FUNCTION;
    }
    if (*len < MB_PDU_SIZE_MIN + WRITE_MUL_SIZE_MIN)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    uint16_t address = mb_get_u16(&pdu[WRITE_MUL_ADDR_OFF]);
    uint16_t count = mb_get_u16(&pdu[WRITE_MUL_COUNT_OFF]);
    uint8_t bytes = pdu[WRITE_MUL_BYTES_OFF];

    if (count < 1 || count > WRITE_MUL_COUNT_MAX || bytes != (count + 7) / 8 ||
        bytes != *len - (MB_PDU_SIZE_MIN + WRITE_MUL_SIZE_MIN))
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    if (!mb_address_range_ok(address, count))
    {
        return MB_EX_ILLEGAL_DATA_ADDRESS;
    }
    mb_exception_t exception =
        coils_access(mb, req, MB_REG_WRITE, address, count, &pdu[WRITE_MUL_VALUES_OFF]);
    if (exception != MB_EX_NONE)
    {
        return exception;
    }
    /* The response is the function code, address and count of the request. */
    *len = WRITE_MUL_BYTES_OFF;
    return MB_EX_NONE;
}
#endif
