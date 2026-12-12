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

/*
 * Built-in functions of the four data tables. Apart from FC23, a request
 * has the same layout whatever the table it addresses, so one function
 * serves each kind of request:
 *
 *   read            FC01 coils, FC02 discrete inputs, FC03 holding
 *                   registers, FC04 input registers
 *                   request   fc, address(2), count(2)
 *                   response  fc, bytes(1), values
 *   write           FC05 coil, FC06 holding register
 *                   request   fc, address(2), value(2)
 *                   response  echo of the request
 *   write multiple  FC15 coils, FC16 holding registers
 *                   request   fc, address(2), count(2), bytes(1), values
 *                   response  fc, address(2), count(2)
 *
 * Bits (coils, discrete inputs) are packed eight per byte; registers take
 * two bytes each, high byte first.
 */
#include "mb_internal.h"

#define ADDR_OFF (MB_PDU_DATA_OFF + 0)
#define COUNT_OFF (MB_PDU_DATA_OFF + 2)
#define VALUE_OFF (MB_PDU_DATA_OFF + 2) /* write */
#define BYTES_OFF (MB_PDU_DATA_OFF + 4) /* write multiple */
#define VALUES_OFF (MB_PDU_DATA_OFF + 5)
#define FIXED_LEN (MB_PDU_SIZE_MIN + 4)         /* read, write */
#define WRITE_MUL_LEN_MIN (MB_PDU_SIZE_MIN + 5) /* write multiple, without values */

/* Response of the reads */
#define RSP_BYTES_OFF (MB_PDU_DATA_OFF + 0)
#define RSP_VALUES_OFF (MB_PDU_DATA_OFF + 1)

/* Most items per request */
#define BITS_READ_MAX 0x07D0
#define BITS_WRITE_MAX 0x07B0
#define REGS_READ_MAX 0x007D
#define REGS_WRITE_MAX 0x007B

/* What table_request() does, or-ed with the table (an mb_table_t). */
#define OP_TABLE 0x0F
#define OP_KIND 0x30
#define OP_READ 0x00
#define OP_WRITE 0x10
#define OP_WRITE_MUL 0x20

/* FC23 Read/Write Multiple Registers: fc, read address(2), read count(2),
 * write address(2), write count(2), bytes(1), values. The response is that
 * of a read. */
#define RW_READ_ADDR_OFF (MB_PDU_DATA_OFF + 0)
#define RW_READ_COUNT_OFF (MB_PDU_DATA_OFF + 2)
#define RW_WRITE_ADDR_OFF (MB_PDU_DATA_OFF + 4)
#define RW_WRITE_COUNT_OFF (MB_PDU_DATA_OFF + 6)
#define RW_BYTES_OFF (MB_PDU_DATA_OFF + 8)
#define RW_WRITE_VALUES_OFF (MB_PDU_DATA_OFF + 9)
#define RW_LEN_MIN (MB_PDU_SIZE_MIN + 9)
#define RW_READ_COUNT_MAX 0x007D
#define RW_WRITE_COUNT_MAX 0x0079

#define MB_FUNC_TABLE_ENABLED                                                                      \
    (MB_FUNC_READ_COILS_ENABLED || MB_FUNC_READ_DISCRETE_INPUTS_ENABLED ||                         \
     MB_FUNC_READ_HOLDING_ENABLED || MB_FUNC_READ_INPUT_ENABLED || MB_FUNC_WRITE_COIL_ENABLED ||   \
     MB_FUNC_WRITE_HOLDING_ENABLED || MB_FUNC_WRITE_MULTIPLE_COILS_ENABLED ||                      \
     MB_FUNC_WRITE_MULTIPLE_HOLDING_ENABLED)

#if MB_FUNC_TABLE_ENABLED || MB_FUNC_READWRITE_HOLDING_ENABLED
/* The access of `req` to `count` items of `table` from protocol address
 * `address`. */
/* Not inline: three copies of the request copy cost more than the calls. */
MB_NOINLINE static void set_access(mb_request_t *access, const mb_request_t *req, uint_fast8_t op,
                                   uint_fast16_t address, uint_fast16_t count)
{
    *access = *req;
    access->table = (mb_table_t)(op & OP_TABLE);
    access->mode = (op & OP_KIND) == OP_READ ? MB_REG_READ : MB_REG_WRITE;
    access->address = (uint16_t)(address + 1);
    access->count = (uint16_t)count;
}
#endif

#if MB_FUNC_TABLE_ENABLED
/* Size of `count` items in a PDU. */
static uint_fast16_t item_bytes(bool bits, uint_fast16_t count)
{
    return bits ? (count + 7) / 8 : count * 2;
}

/* Executes a read, write or write multiple request (op: OP_READ, OP_WRITE
 * or OP_WRITE_MUL, or-ed with the table). */
static mb_exception_t table_request(mb_t *mb, const mb_request_t *req, uint8_t *pdu, uint16_t *len,
                                    uint_fast8_t op)
{
    mb_table_t table = (mb_table_t)(op & OP_TABLE);
    uint_fast8_t kind = op & OP_KIND;
    bool bits = table == MB_TABLE_COILS || table == MB_TABLE_DISCRETE;

    /* A read by broadcast has no one to answer to. */
    if (mb_data_callback(mb, table) == NULL || (kind == OP_READ && req->broadcast))
    {
        return MB_EX_ILLEGAL_FUNCTION;
    }
    uint_fast16_t n = *len;
    if (kind == OP_WRITE_MUL ? n < WRITE_MUL_LEN_MIN : n != FIXED_LEN)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }

    uint_fast16_t address = mb_get_u16(&pdu[ADDR_OFF]);
    uint_fast16_t count = 1;
    uint_fast16_t max = 1;
    uint8_t *values = &pdu[VALUE_OFF];
    uint8_t coil[2];
    if (kind == OP_READ)
    {
        count = mb_get_u16(&pdu[COUNT_OFF]);
        max = bits ? BITS_READ_MAX : REGS_READ_MAX;
        values = &pdu[RSP_VALUES_OFF];
    }
    else if (kind == OP_WRITE_MUL)
    {
        count = mb_get_u16(&pdu[COUNT_OFF]);
        max = bits ? BITS_WRITE_MAX : REGS_WRITE_MAX;
        values = &pdu[VALUES_OFF];
        uint_fast8_t bytes = pdu[BYTES_OFF];
        if (bytes != item_bytes(bits, count) || bytes != n - WRITE_MUL_LEN_MIN)
        {
            return MB_EX_ILLEGAL_DATA_VALUE;
        }
    }
    else if (bits)
    {
        /* A coil is written as 0xFF00 (on) or 0x0000 (off), and passed to
         * the callback packed like the coils of FC15. */
        uint_fast8_t hi = pdu[VALUE_OFF];
        if (pdu[VALUE_OFF + 1] != 0x00 || (hi != 0xFF && hi != 0x00))
        {
            return MB_EX_ILLEGAL_DATA_VALUE;
        }
        coil[0] = (uint8_t)(hi & 1);
        coil[1] = 0;
        values = coil;
    }
    if (count < 1 || count > max)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    if (!mb_address_range_ok(address, count))
    {
        return MB_EX_ILLEGAL_DATA_ADDRESS;
    }

    mb_request_t access;
    set_access(&access, req, op, address, count);
    mb_exception_t exception = mb_authorize(mb, &access);
    if (exception == MB_EX_NONE)
    {
        exception = mb_access(mb, &access, values);
    }
    if (exception != MB_EX_NONE)
    {
        return exception;
    }
    if (kind == OP_READ)
    {
        uint_fast16_t bytes = item_bytes(bits, count);
        pdu[RSP_BYTES_OFF] = (uint8_t)bytes;
        *len = (uint16_t)(RSP_VALUES_OFF + bytes);
    }
    else if (kind == OP_WRITE_MUL)
    {
        /* The function code, address and count of the request. */
        *len = BYTES_OFF;
    }
    /* A single write echoes the request. */
    return MB_EX_NONE;
}
#endif

#if MB_FUNC_READ_COILS_ENABLED
mb_exception_t mb_func_read_coils(mb_t *mb, const mb_request_t *req, uint8_t *pdu, uint16_t *len)
{
    return table_request(mb, req, pdu, len, OP_READ | MB_TABLE_COILS);
}
#endif

#if MB_FUNC_READ_DISCRETE_INPUTS_ENABLED
mb_exception_t mb_func_read_discrete_inputs(mb_t *mb, const mb_request_t *req, uint8_t *pdu,
                                            uint16_t *len)
{
    return table_request(mb, req, pdu, len, OP_READ | MB_TABLE_DISCRETE);
}
#endif

#if MB_FUNC_READ_HOLDING_ENABLED
mb_exception_t mb_func_read_holding_registers(mb_t *mb, const mb_request_t *req, uint8_t *pdu,
                                              uint16_t *len)
{
    return table_request(mb, req, pdu, len, OP_READ | MB_TABLE_HOLDING);
}
#endif

#if MB_FUNC_READ_INPUT_ENABLED
mb_exception_t mb_func_read_input_registers(mb_t *mb, const mb_request_t *req, uint8_t *pdu,
                                            uint16_t *len)
{
    return table_request(mb, req, pdu, len, OP_READ | MB_TABLE_INPUT);
}
#endif

#if MB_FUNC_WRITE_COIL_ENABLED
mb_exception_t mb_func_write_coil(mb_t *mb, const mb_request_t *req, uint8_t *pdu, uint16_t *len)
{
    return table_request(mb, req, pdu, len, OP_WRITE | MB_TABLE_COILS);
}
#endif

#if MB_FUNC_WRITE_HOLDING_ENABLED
mb_exception_t mb_func_write_holding_register(mb_t *mb, const mb_request_t *req, uint8_t *pdu,
                                              uint16_t *len)
{
    return table_request(mb, req, pdu, len, OP_WRITE | MB_TABLE_HOLDING);
}
#endif

#if MB_FUNC_WRITE_MULTIPLE_COILS_ENABLED
mb_exception_t mb_func_write_multiple_coils(mb_t *mb, const mb_request_t *req, uint8_t *pdu,
                                            uint16_t *len)
{
    return table_request(mb, req, pdu, len, OP_WRITE_MUL | MB_TABLE_COILS);
}
#endif

#if MB_FUNC_WRITE_MULTIPLE_HOLDING_ENABLED
mb_exception_t mb_func_write_multiple_holding_registers(mb_t *mb, const mb_request_t *req,
                                                        uint8_t *pdu, uint16_t *len)
{
    return table_request(mb, req, pdu, len, OP_WRITE_MUL | MB_TABLE_HOLDING);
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
    if (*len < RW_LEN_MIN)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    uint_fast16_t read_address = mb_get_u16(&pdu[RW_READ_ADDR_OFF]);
    uint_fast16_t read_count = mb_get_u16(&pdu[RW_READ_COUNT_OFF]);
    uint_fast16_t write_address = mb_get_u16(&pdu[RW_WRITE_ADDR_OFF]);
    uint_fast16_t write_count = mb_get_u16(&pdu[RW_WRITE_COUNT_OFF]);
    uint_fast16_t bytes = pdu[RW_BYTES_OFF];

    if (read_count < 1 || read_count > RW_READ_COUNT_MAX || write_count < 1 ||
        write_count > RW_WRITE_COUNT_MAX || bytes != 2 * write_count ||
        bytes != *len - (uint_fast16_t)RW_LEN_MIN)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    if (!mb_address_range_ok(read_address, read_count) ||
        !mb_address_range_ok(write_address, write_count))
    {
        return MB_EX_ILLEGAL_DATA_ADDRESS;
    }

    /* Both accesses are authorized before either is made. */
    mb_request_t write;
    mb_request_t read;
    set_access(&write, req, OP_WRITE | MB_TABLE_HOLDING, write_address, write_count);
    set_access(&read, req, OP_READ | MB_TABLE_HOLDING, read_address, read_count);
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
