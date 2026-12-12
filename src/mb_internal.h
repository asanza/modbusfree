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
 * Private declarations shared by the stack's source files.
 */
#ifndef MODBUSFREE_MB_INTERNAL_H
#define MODBUSFREE_MB_INTERNAL_H

#include "modbusfree.h"

#if MB_ASSERT_ENABLED
#include <assert.h>
#define MB_ASSERT(x) assert(x)
#else
#define MB_ASSERT(x) ((void)0)
#endif

#include <stddef.h>

/* Instance states. Zero is "not initialised" so a zeroed mb_t is safe. */
enum
{
    MB_STATE_NOT_INITIALIZED = 0,
    MB_STATE_DISABLED,
    MB_STATE_ENABLED
};

/* A serial request between "frame received" and its response. While it is
 * held, received characters are not stored, so the buffer still contains the
 * request that was checked when it is executed (SR-07). */
enum
{
    MB_HOLD_NONE,       /* receiving normally */
    MB_HOLD_REQUEST,    /* a complete frame waits in the buffer */
    MB_HOLD_INTERRUPTED /* ... and the master has started talking again */
};

/* Address used for TCP requests: TCP has no slave address on the wire. */
#define MB_TCP_PSEUDO_ADDRESS 255

/* A transmission mode. All functions run in task context except the on_*
 * functions, which are called by the port, typically from interrupts. */
typedef struct mb_transport
{
    mb_err_t (*init)(mb_t *mb, const mb_config_t *config);
    void (*start)(mb_t *mb);
    void (*stop)(mb_t *mb);
    void (*close)(mb_t *mb);
    /* Returns the received frame. `pdu` points into a buffer with room for
     * the response, which send() takes back. */
    mb_err_t (*receive)(mb_t *mb, uint8_t *address, uint8_t **pdu, uint16_t *len);
    mb_err_t (*send)(mb_t *mb, uint8_t address, uint8_t *pdu, uint16_t len);
    /* Optional. The received frame is not going to be answered (bad
     * checksum, another slave, broadcast): the receive buffer is free. */
    void (*release)(mb_t *mb);
    /* Received characters, from mb_port_on_rx (one), _rx_bytes or _rx_frame
     * (end_of_frame set). */
    bool (*on_rx_bytes)(mb_t *mb, const uint8_t *data, uint16_t len, bool end_of_frame);
    bool (*on_tx_empty)(mb_t *mb);
    bool (*on_tx_done)(mb_t *mb);
    bool (*on_timer)(mb_t *mb);
} mb_transport_t;

#if MB_RTU_ENABLED
extern const mb_transport_t mb_rtu_transport;
#endif
#if MB_ASCII_ENABLED
extern const mb_transport_t mb_ascii_transport;
#endif
#if MB_TCP_ENABLED
extern const mb_transport_t mb_tcp_transport;
#endif

static inline void mb_enter_critical(mb_t *mb)
{
    if (mb->port->enter_critical != NULL)
    {
        mb->port->enter_critical(mb->port_ctx);
    }
}

static inline void mb_exit_critical(mb_t *mb)
{
    if (mb->port->exit_critical != NULL)
    {
        mb->port->exit_critical(mb->port_ctx);
    }
}

/* Big endian 16 bit value at p. */
static inline uint16_t mb_get_u16(const uint8_t *p)
{
    return (uint16_t)(((unsigned)p[0] << 8) | p[1]);
}

/* Maps a callback error to the exception sent to the master. */
mb_exception_t mb_error_to_exception(mb_err_t error);

/* True if `count` items starting at protocol address `address` can be
 * passed to a callback: callbacks get 1-based 16-bit addresses, so the last
 * item must be at protocol address 0xFFFE or below. */
static inline bool mb_address_range_ok(uint16_t address, uint16_t count)
{
    return (uint32_t)address + count <= 0xFFFFu;
}

#endif
