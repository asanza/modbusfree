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

#define BITS_PER_BYTE 8U

void mb_util_set_bits(uint8_t *buf, uint16_t bit_offset, uint8_t nbits, uint8_t value)
{
    MB_ASSERT(nbits >= 1 && nbits <= 8);

    uint16_t byte_offset = (uint16_t)(bit_offset / BITS_PER_BYTE);
    unsigned shift = bit_offset % BITS_PER_BYTE;
    unsigned mask = ((1U << nbits) - 1U) << shift;
    unsigned bits = ((unsigned)value << shift) & mask;

    /* The bits may span two bytes; only touch the second when they do. */
    unsigned word = buf[byte_offset];
    if (shift + nbits > BITS_PER_BYTE)
    {
        word |= (unsigned)buf[byte_offset + 1] << BITS_PER_BYTE;
    }
    word = (word & ~mask) | bits;
    buf[byte_offset] = (uint8_t)(word & 0xFF);
    if (shift + nbits > BITS_PER_BYTE)
    {
        buf[byte_offset + 1] = (uint8_t)(word >> BITS_PER_BYTE);
    }
}

uint8_t mb_util_get_bits(const uint8_t *buf, uint16_t bit_offset, uint8_t nbits)
{
    MB_ASSERT(nbits >= 1 && nbits <= 8);

    uint16_t byte_offset = (uint16_t)(bit_offset / BITS_PER_BYTE);
    unsigned shift = bit_offset % BITS_PER_BYTE;
    unsigned word = buf[byte_offset];
    if (shift + nbits > BITS_PER_BYTE)
    {
        word |= (unsigned)buf[byte_offset + 1] << BITS_PER_BYTE;
    }
    return (uint8_t)((word >> shift) & ((1U << nbits) - 1U));
}
