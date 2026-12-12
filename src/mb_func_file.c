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

/*
 * Read File Record (FC20):
 *   request   fc, bytes(1), sub-requests: reference type(1) = 6, file(2),
 *             record(2), record count(2)
 *   response  fc, data length(1), per sub-request: length(1), reference
 *             type(1), records (2 * count)
 * Write File Record (FC21):
 *   request   fc, bytes(1), sub-requests: reference type(1) = 6, file(2),
 *             record(2), record count(2), records (2 * count)
 *   response  echo of the request
 *
 * Files are numbered 1..65535 and hold records 0..9999. Every sub-request
 * is checked, and authorized, before any record is read or written.
 */
#define FILE_BYTES_OFF (MB_PDU_DATA_OFF)
#define FILE_SUBS_OFF (MB_PDU_DATA_OFF + 1)
#define FILE_SUB_SIZE 7 /* reference type + file + record + count */
#define FILE_REF_TYPE 6
#define FILE_RECORD_MAX 9999u
#define FILE_READ_BYTES_MAX 0xF5
#define FILE_READ_SUBS_MAX (FILE_READ_BYTES_MAX / FILE_SUB_SIZE) /* 35 */
#define FILE_READ_RECORDS_MAX 123                                /* per sub-request */

#if MB_FUNC_READ_FILE_ENABLED || MB_FUNC_WRITE_FILE_ENABLED

typedef struct
{
    uint8_t ref_type;
    uint16_t file;
    uint16_t record;
    uint16_t count;
} file_sub_t;

static file_sub_t parse_sub(const uint8_t *p)
{
    file_sub_t sub;
    sub.ref_type = p[0];
    sub.file = mb_get_u16(&p[1]);
    sub.record = mb_get_u16(&p[3]);
    sub.count = mb_get_u16(&p[5]);
    return sub;
}

static bool sub_address_ok(const file_sub_t *sub)
{
    return sub->ref_type == FILE_REF_TYPE && sub->file != 0 && sub->record <= FILE_RECORD_MAX &&
           (uint32_t)sub->record + sub->count - 1 <= FILE_RECORD_MAX;
}

static mb_request_t file_access(const mb_request_t *req, mb_reg_mode_t mode, uint16_t file,
                                uint16_t record, uint16_t count)
{
    mb_request_t access = *req;
    access.table = MB_TABLE_FILE;
    access.mode = mode;
    access.file = file;
    access.address = record;
    access.count = count;
    return access;
}

#endif

#if MB_FUNC_WRITE_FILE_ENABLED
mb_exception_t mb_func_write_file_record(mb_t *mb, const mb_request_t *req, uint8_t *pdu,
                                         uint16_t *len)
{
    if (mb_data_callback(mb, MB_TABLE_FILE) == NULL)
    {
        return MB_EX_ILLEGAL_FUNCTION;
    }
    if (*len < FILE_SUBS_OFF || pdu[FILE_BYTES_OFF] != *len - FILE_SUBS_OFF)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }

    /* Structure first: every sub-request and its records within the frame. */
    uint16_t end = *len;
    uint16_t pos = FILE_SUBS_OFF;
    if (pos == end)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    while (pos < end)
    {
        if (end - pos < FILE_SUB_SIZE)
        {
            return MB_EX_ILLEGAL_DATA_VALUE;
        }
        file_sub_t sub = parse_sub(&pdu[pos]);
        if (sub.count < 1 || (uint32_t)FILE_SUB_SIZE + 2u * sub.count > (uint32_t)(end - pos))
        {
            return MB_EX_ILLEGAL_DATA_VALUE;
        }
        pos = (uint16_t)(pos + FILE_SUB_SIZE + 2 * sub.count);
    }
    /* Then addresses, then permission, for all of them. */
    for (pos = FILE_SUBS_OFF; pos < end;)
    {
        file_sub_t sub = parse_sub(&pdu[pos]);
        if (!sub_address_ok(&sub))
        {
            return MB_EX_ILLEGAL_DATA_ADDRESS;
        }
        pos = (uint16_t)(pos + FILE_SUB_SIZE + 2 * sub.count);
    }
    for (pos = FILE_SUBS_OFF; pos < end;)
    {
        file_sub_t sub = parse_sub(&pdu[pos]);
        mb_request_t access = file_access(req, MB_REG_WRITE, sub.file, sub.record, sub.count);
        mb_exception_t exception = mb_authorize(mb, &access);
        if (exception != MB_EX_NONE)
        {
            return exception;
        }
        pos = (uint16_t)(pos + FILE_SUB_SIZE + 2 * sub.count);
    }
    for (pos = FILE_SUBS_OFF; pos < end;)
    {
        file_sub_t sub = parse_sub(&pdu[pos]);
        mb_request_t access = file_access(req, MB_REG_WRITE, sub.file, sub.record, sub.count);
        mb_exception_t exception = mb_access(mb, &access, &pdu[pos + FILE_SUB_SIZE]);
        if (exception != MB_EX_NONE)
        {
            return exception;
        }
        pos = (uint16_t)(pos + FILE_SUB_SIZE + 2 * sub.count);
    }
    /* The response echoes the request. */
    return MB_EX_NONE;
}
#endif

#if MB_FUNC_READ_FILE_ENABLED
mb_exception_t mb_func_read_file_record(mb_t *mb, const mb_request_t *req, uint8_t *pdu,
                                        uint16_t *len)
{
    /* A read by broadcast has no one to answer to. */
    if (mb_data_callback(mb, MB_TABLE_FILE) == NULL || req->broadcast)
    {
        return MB_EX_ILLEGAL_FUNCTION;
    }
    if (*len < FILE_SUBS_OFF)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    uint8_t bytes = pdu[FILE_BYTES_OFF];
    if (bytes != *len - FILE_SUBS_OFF || bytes < FILE_SUB_SIZE || bytes > FILE_READ_BYTES_MAX ||
        bytes % FILE_SUB_SIZE != 0)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }

    /* The responses overwrite the sub-requests, so keep a copy (6 bytes
     * each, at most 35). */
    struct
    {
        uint16_t file, record, count;
    } subs[FILE_READ_SUBS_MAX];
    uint16_t n = (uint16_t)(bytes / FILE_SUB_SIZE);
    uint32_t rsp_len = FILE_SUBS_OFF;
    bool addresses_ok = true;
    for (uint16_t i = 0; i < n; i++)
    {
        file_sub_t sub = parse_sub(&pdu[FILE_SUBS_OFF + i * FILE_SUB_SIZE]);
        if (sub.count < 1 || sub.count > FILE_READ_RECORDS_MAX)
        {
            return MB_EX_ILLEGAL_DATA_VALUE;
        }
        addresses_ok = addresses_ok && sub_address_ok(&sub);
        subs[i].file = sub.file;
        subs[i].record = sub.record;
        subs[i].count = sub.count;
        rsp_len += 2u + 2u * sub.count;
    }
    if (rsp_len > MB_PDU_SIZE_MAX)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    if (!addresses_ok)
    {
        return MB_EX_ILLEGAL_DATA_ADDRESS;
    }
    for (uint16_t i = 0; i < n; i++)
    {
        mb_request_t access =
            file_access(req, MB_REG_READ, subs[i].file, subs[i].record, subs[i].count);
        mb_exception_t exception = mb_authorize(mb, &access);
        if (exception != MB_EX_NONE)
        {
            return exception;
        }
    }

    uint16_t pos = FILE_SUBS_OFF;
    for (uint16_t i = 0; i < n; i++)
    {
        mb_request_t access =
            file_access(req, MB_REG_READ, subs[i].file, subs[i].record, subs[i].count);
        mb_exception_t exception = mb_access(mb, &access, &pdu[pos + 2]);
        if (exception != MB_EX_NONE)
        {
            return exception;
        }
        pdu[pos] = (uint8_t)(1 + 2 * subs[i].count);
        pdu[pos + 1] = FILE_REF_TYPE;
        pos = (uint16_t)(pos + 2 + 2 * subs[i].count);
    }
    pdu[FILE_BYTES_OFF] = (uint8_t)(rsp_len - FILE_SUBS_OFF);
    *len = (uint16_t)rsp_len;
    return MB_EX_NONE;
}
#endif
