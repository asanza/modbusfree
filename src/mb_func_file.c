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
 * Request (one sub-request supported):
 *   fc, bytes(1), reference type(1) = 6, file(2), record(2), record count(2)
 *   [FC21: record data (2 * record count)]
 * FC20 response:
 *   fc, data length(1), sub-response length(1), reference type(1), data
 * FC21 response: echo of the request.
 */
#define FILE_BYTES_OFF (MB_PDU_DATA_OFF)
#define FILE_REF_TYPE_OFF (MB_PDU_DATA_OFF + 1)
#define FILE_NUM_OFF (MB_PDU_DATA_OFF + 2)
#define FILE_REC_NUM_OFF (MB_PDU_DATA_OFF + 4)
#define FILE_REC_LEN_OFF (MB_PDU_DATA_OFF + 6)
#define FILE_DATA_OFF (MB_PDU_DATA_OFF + 8)
#define FILE_SUB_REQ_SIZE 7 /* reference type + file + record + count */
#define FILE_REF_TYPE 6
#define FILE_MAX_DATA (MB_PDU_SIZE_MAX - FILE_SUB_REQ_SIZE)
#define FILE_MAX_RECORDS (FILE_MAX_DATA / 2)

#define FILE_RSP_LEN_OFF (MB_PDU_DATA_OFF + 1)
#define FILE_RSP_TYPE_OFF (MB_PDU_DATA_OFF + 2)
#define FILE_RSP_DATA_OFF (MB_PDU_DATA_OFF + 3)

#if MB_FUNC_WRITE_FILE_ENABLED
mb_exception_t mb_func_write_file_record(mb_t *mb, uint8_t *pdu, uint16_t *len)
{
    if (mb->callbacks == NULL || mb->callbacks->file == NULL)
    {
        return MB_EX_ILLEGAL_FUNCTION;
    }
    if (*len < FILE_DATA_OFF)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    uint8_t bytes = pdu[FILE_BYTES_OFF];
    uint8_t ref_type = pdu[FILE_REF_TYPE_OFF];
    uint16_t file = mb_get_u16(&pdu[FILE_NUM_OFF]);
    uint16_t record = mb_get_u16(&pdu[FILE_REC_NUM_OFF]);
    uint16_t records = mb_get_u16(&pdu[FILE_REC_LEN_OFF]);

    /* TODO: several sub-requests per request, as the specification allows. */
    if (records > FILE_MAX_RECORDS || bytes != FILE_SUB_REQ_SIZE + 2 * records ||
        *len < MB_PDU_DATA_OFF + 1 + bytes)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    if (ref_type != FILE_REF_TYPE)
    {
        return MB_EX_ILLEGAL_DATA_ADDRESS;
    }
    mb_err_t status =
        mb->callbacks->file(mb->user, &pdu[FILE_DATA_OFF], file, record, records, MB_REG_WRITE);
    /* The response echoes the request. */
    return mb_error_to_exception(status);
}
#endif

#if MB_FUNC_READ_FILE_ENABLED
mb_exception_t mb_func_read_file_record(mb_t *mb, uint8_t *pdu, uint16_t *len)
{
    if (mb->callbacks == NULL || mb->callbacks->file == NULL)
    {
        return MB_EX_ILLEGAL_FUNCTION;
    }
    /* TODO: several sub-requests per request, as the specification allows. */
    if (*len != FILE_DATA_OFF)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    uint8_t bytes = pdu[FILE_BYTES_OFF];
    uint8_t ref_type = pdu[FILE_REF_TYPE_OFF];
    uint16_t file = mb_get_u16(&pdu[FILE_NUM_OFF]);
    uint16_t record = mb_get_u16(&pdu[FILE_REC_NUM_OFF]);
    uint16_t records = mb_get_u16(&pdu[FILE_REC_LEN_OFF]);

    if (bytes != FILE_SUB_REQ_SIZE || records > FILE_MAX_RECORDS)
    {
        return MB_EX_ILLEGAL_DATA_VALUE;
    }
    if (ref_type != FILE_REF_TYPE)
    {
        return MB_EX_ILLEGAL_DATA_ADDRESS;
    }
    mb_err_t status =
        mb->callbacks->file(mb->user, &pdu[FILE_RSP_DATA_OFF], file, record, records, MB_REG_READ);
    if (status != MB_OK)
    {
        return mb_error_to_exception(status);
    }
    uint16_t data_len = (uint16_t)(2 * records);
    pdu[FILE_BYTES_OFF] = (uint8_t)(2 + data_len);
    pdu[FILE_RSP_LEN_OFF] = (uint8_t)(1 + data_len);
    pdu[FILE_RSP_TYPE_OFF] = ref_type;
    *len = (uint16_t)(FILE_RSP_DATA_OFF + data_len);
    return MB_EX_NONE;
}
#endif
