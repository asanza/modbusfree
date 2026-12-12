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

/* FC03 Read Holding Registers: fc, address(2), count(2) */
#define READ_ADDR_OFF (MB_PDU_DATA_OFF + 0)
#define READ_COUNT_OFF (MB_PDU_DATA_OFF + 2)
#define READ_SIZE 4
#define READ_COUNT_MAX MB_READ_REGS_MAX

/* FC06 Write Single Register: fc, address(2), value(2) */
#define WRITE_ADDR_OFF (MB_PDU_DATA_OFF + 0)
#define WRITE_VALUE_OFF (MB_PDU_DATA_OFF + 2)
#define WRITE_SIZE 4

/* FC16 Write Multiple Registers: fc, address(2), count(2), bytes(1), values */
#define WRITE_MUL_ADDR_OFF (MB_PDU_DATA_OFF + 0)
#define WRITE_MUL_COUNT_OFF (MB_PDU_DATA_OFF + 2)
#define WRITE_MUL_BYTES_OFF (MB_PDU_DATA_OFF + 4)
#define WRITE_MUL_VALUES_OFF (MB_PDU_DATA_OFF + 5)
#define WRITE_MUL_SIZE_MIN 5
#define WRITE_MUL_COUNT_MAX 0x007B

/* FC23 Read/Write Multiple Registers: fc, read address(2), read count(2),
 * write address(2), write count(2), bytes(1), values */
#define RW_READ_ADDR_OFF (MB_PDU_DATA_OFF + 0)
#define RW_READ_COUNT_OFF (MB_PDU_DATA_OFF + 2)
#define RW_WRITE_ADDR_OFF (MB_PDU_DATA_OFF + 4)
#define RW_WRITE_COUNT_OFF (MB_PDU_DATA_OFF + 6)
#define RW_BYTES_OFF (MB_PDU_DATA_OFF + 8)
#define RW_WRITE_VALUES_OFF (MB_PDU_DATA_OFF + 9)
#define RW_SIZE_MIN 9
#define RW_READ_COUNT_MAX MB_READ_REGS_MAX
#define RW_WRITE_COUNT_MAX 0x0079

/* Response of the read functions: fc, bytes(1), values */
#define RSP_BYTES_OFF (MB_PDU_DATA_OFF + 0)
#define RSP_VALUES_OFF (MB_PDU_DATA_OFF + 1)

#if MB_FUNC_READ_HOLDING_ENABLED || MB_FUNC_WRITE_HOLDING_ENABLED ||                               \
    MB_FUNC_WRITE_MULTIPLE_HOLDING_ENABLED || MB_FUNC_READWRITE_HOLDING_ENABLED
static mb_request_t holding_access(const mb_request_t *req, mb_reg_mode_t mode, uint16_t address,
                                   uint16_t count)
{
    mb_request_t access = *req;
    access.table = MB_TABLE_HOLDING;
    access.mode = mode;
    access.address = (uint16_t)(address + 1);
    access.count = count;
    return access;
}

/* Authorizes and performs one access. */
static mb_exception_t authorize_and_access(mb_t *mb, const mb_request_t *access, uint8_t *buf)
{
    mb_exception_t exception = mb_authorize(mb, access);
    return exception != MB_EX_NONE ? exception : mb_access(mb, access, buf);
}

#endif

#if MB_FUNC_WRITE_HOLDING_ENABLED
mb_exception_t mb_func_write_holding_register(mb_t *mb, const mb_request_t *req, uint8_t *pdu,
                                              uint16_t *len)
{
    if (mb_data_callback(mb, MB_TABLE_HOLDING) == NULL)
    {
        return MB_EX_ILLEGAL_FUNCTION;
    }
    if (*len != MB_PDU_SIZE_MIN + WRITE_SIZE)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    uint16_t address = mb_get_u16(&pdu[WRITE_ADDR_OFF]);
    if (!mb_address_range_ok(address, 1))
    {
        return MB_EX_ILLEGAL_DATA_ADDRESS;
    }
    mb_request_t access = holding_access(req, MB_REG_WRITE, address, 1);
    /* The response echoes the request. */
    return authorize_and_access(mb, &access, &pdu[WRITE_VALUE_OFF]);
}
#endif

#if MB_FUNC_WRITE_MULTIPLE_HOLDING_ENABLED
mb_exception_t mb_func_write_multiple_holding_registers(mb_t *mb, const mb_request_t *req,
                                                        uint8_t *pdu, uint16_t *len)
{
    if (mb_data_callback(mb, MB_TABLE_HOLDING) == NULL)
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

    if (count < 1 || count > WRITE_MUL_COUNT_MAX || bytes != 2 * count ||
        bytes != *len - (MB_PDU_SIZE_MIN + WRITE_MUL_SIZE_MIN))
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    if (!mb_address_range_ok(address, count))
    {
        return MB_EX_ILLEGAL_DATA_ADDRESS;
    }
    mb_request_t access = holding_access(req, MB_REG_WRITE, address, count);
    mb_exception_t exception = authorize_and_access(mb, &access, &pdu[WRITE_MUL_VALUES_OFF]);
    if (exception != MB_EX_NONE)
    {
        return exception;
    }
    /* The response is the function code, address and count of the request. */
    *len = WRITE_MUL_BYTES_OFF;
    return MB_EX_NONE;
}
#endif

#if MB_FUNC_READ_HOLDING_ENABLED
mb_exception_t mb_func_read_holding_registers(mb_t *mb, const mb_request_t *req, uint8_t *pdu,
                                              uint16_t *len)
{
    /* A read by broadcast has no one to answer to. */
    if (mb_data_callback(mb, MB_TABLE_HOLDING) == NULL || req->broadcast)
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
    mb_request_t access = holding_access(req, MB_REG_READ, address, count);
    mb_exception_t exception = authorize_and_access(mb, &access, &pdu[RSP_VALUES_OFF]);
    if (exception != MB_EX_NONE)
    {
        return exception;
    }
    pdu[RSP_BYTES_OFF] = (uint8_t)(count * 2);
    *len = (uint16_t)(RSP_VALUES_OFF + count * 2);
    return MB_EX_NONE;
}
#endif

#if MB_FUNC_READWRITE_HOLDING_ENABLED
mb_exception_t mb_func_read_write_multiple_holding_registers(mb_t *mb, const mb_request_t *req,
                                                             uint8_t *pdu, uint16_t *len)
{
    if (mb_data_callback(mb, MB_TABLE_HOLDING) == NULL || req->broadcast)
    {
        return MB_EX_ILLEGAL_FUNCTION;
    }
    if (*len < MB_PDU_SIZE_MIN + RW_SIZE_MIN)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    uint16_t read_address = mb_get_u16(&pdu[RW_READ_ADDR_OFF]);
    uint16_t read_count = mb_get_u16(&pdu[RW_READ_COUNT_OFF]);
    uint16_t write_address = mb_get_u16(&pdu[RW_WRITE_ADDR_OFF]);
    uint16_t write_count = mb_get_u16(&pdu[RW_WRITE_COUNT_OFF]);
    uint8_t bytes = pdu[RW_BYTES_OFF];

    if (read_count < 1 || read_count > RW_READ_COUNT_MAX || write_count < 1 ||
        write_count > RW_WRITE_COUNT_MAX || bytes != 2 * write_count ||
        bytes != *len - (MB_PDU_SIZE_MIN + RW_SIZE_MIN))
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    if (!mb_address_range_ok(read_address, read_count) ||
        !mb_address_range_ok(write_address, write_count))
    {
        return MB_EX_ILLEGAL_DATA_ADDRESS;
    }

    /* Both accesses are authorized before either is made. */
    mb_request_t write = holding_access(req, MB_REG_WRITE, write_address, write_count);
    mb_request_t read = holding_access(req, MB_REG_READ, read_address, read_count);
    mb_exception_t exception = mb_authorize(mb, &write);
    if (exception == MB_EX_NONE)
    {
        exception = mb_authorize(mb, &read);
    }
    /* Write first, then read: the response reflects the write. */
    if (exception == MB_EX_NONE)
    {
        exception = mb_access(mb, &write, &pdu[RW_WRITE_VALUES_OFF]);
    }
    if (exception == MB_EX_NONE)
    {
        exception = mb_access(mb, &read, &pdu[RSP_VALUES_OFF]);
    }
    if (exception != MB_EX_NONE)
    {
        return exception;
    }
    pdu[RSP_BYTES_OFF] = (uint8_t)(read_count * 2);
    *len = (uint16_t)(RSP_VALUES_OFF + read_count * 2);
    return MB_EX_NONE;
}
#endif
