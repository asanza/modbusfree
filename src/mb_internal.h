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

/* Keeps a function out of line where inlining it at every call costs more
 * code than the calls. */
#if defined(__GNUC__)
#define MB_NOINLINE __attribute__((noinline))
#else
#define MB_NOINLINE
#endif

/* Instance states. Zero is "not initialised" so a zeroed mb_t is safe. */
enum
{
    MB_STATE_NOT_INITIALIZED = 0,
    MB_STATE_DISABLED,
    MB_STATE_ENABLED
};

/*
 * Who owns the frame buffer (io.ser.hold, io.tcp.hold). The receiver writes
 * into it only in MB_HOLD_NONE, and mb_poll() reads it only after claiming
 * it, so a request is executed exactly as it was checked (SR-07).
 *
 *   NONE       the receiver owns the buffer.
 *   WAITING    a complete frame waits for mb_poll(). A new frame from the
 *              master cancels it: the master has given up on it.
 *   EXECUTING  mb_poll() owns the buffer. Characters that arrive are not
 *              stored; a serial frame is followed with a running checksum
 *              (the "shadow") so it can be answered "busy" afterwards.
 *   DRAINING   serial: mb_poll() is done, but a shadow frame is still
 *              arriving; its end decides between NONE and BUSY.
 *   BUSY       serial: a valid request arrived during execution and waits
 *              for mb_poll() to answer it with exception 06.
 */
enum
{
    MB_HOLD_NONE,
    MB_HOLD_WAITING,
    MB_HOLD_EXECUTING,
    MB_HOLD_DRAINING,
    MB_HOLD_BUSY
};

/* What a transport's receive() found. */
typedef enum
{
    MB_RX_NONE,    /* nothing to do: the frame was cancelled */
    MB_RX_BAD,     /* bad checksum or format: dropped and counted */
    MB_RX_REQUEST, /* a request to execute */
    MB_RX_BUSY     /* a request to answer with exception 06 */
} mb_rx_t;

/* A transmission mode. All functions run in task context except the on_*
 * functions, which are called by the port, typically from interrupts. */
typedef struct mb_transport
{
    mb_err_t (*init)(mb_t *mb, const mb_config_t *config);
    void (*start)(mb_t *mb);
    void (*stop)(mb_t *mb);
    void (*close)(mb_t *mb);
    /* Claims the received frame. `pdu` points into the frame buffer, which
     * has room for the response; send() or release() gives it back. */
    mb_rx_t (*receive)(mb_t *mb, uint8_t *unit, uint8_t **pdu, uint16_t *len);
    /* Sends the response and releases the buffer. MB_EIO if the response
     * was dropped (the master moved on) or the port failed. */
    mb_err_t (*send)(mb_t *mb, uint8_t *pdu, uint16_t len);
    /* Releases the buffer without a response. */
    void (*release)(mb_t *mb);
    /* Received characters, from mb_port_on_rx (one), _rx_bytes or _rx_frame
     * (end_of_frame set). */
    bool (*on_rx_bytes)(mb_t *mb, const uint8_t *data, uint16_t len, bool end_of_frame);
    /* mb_port_on_tx_empty, or mb_port_on_tx_done with MB_SER_BUFFERED_IO. */
    bool (*on_tx)(mb_t *mb);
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

/* The port's critical section functions, which mb_init() requires. Not
 * inline: a call through the port at every use takes more code. */
void mb_enter_critical(mb_t *mb);
void mb_exit_critical(mb_t *mb);

/* Counters. MB_COUNT where nothing else can update the counter at the same
 * time: in the interrupt handlers, inside a critical section, and for the
 * counters only mb_poll() updates (server_messages, exceptions, busy,
 * no_responses, dropped, denied), which the application reads from the
 * same task. MB_COUNT_LOCKED from task context for the counters the
 * interrupt handlers (or the TCP data callback) update too. */
#if MB_STATS_ENABLED
void mb_count_locked(mb_t *mb, uint32_t *counter);
#define MB_COUNT(mb, field) ((mb)->stats.field++)
#define MB_COUNT_LOCKED(mb, field) mb_count_locked((mb), &(mb)->stats.field)
#else
#define MB_COUNT(mb, field) ((void)0)
#define MB_COUNT_LOCKED(mb, field) ((void)0)
#endif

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
static inline bool mb_address_range_ok(uint_fast16_t address, uint_fast16_t count)
{
    return (uint32_t)address + (uint32_t)count <= 0xFFFFu;
}

/* Data access for the built-in handlers: the callback of `req->table`, or
 * NULL if the application has none. */
mb_data_cb_t mb_data_callback(const mb_t *mb, mb_table_t table);

/* Asks authorize() about `req`. MB_EX_NONE if allowed. */
mb_exception_t mb_authorize(mb_t *mb, const mb_request_t *req);

/* Calls the data callback for `req` (already authorized). */
mb_exception_t mb_access(mb_t *mb, const mb_request_t *req, uint8_t *buf);

#if MB_RTU_ENABLED || MB_ASCII_ENABLED
/* Frame ownership shared by RTU and ASCII (mb_ser.c). The first three run
 * in the receive interrupt, the others in mb_poll(). */
void mb_ser_frame_start(mb_t *mb);
bool mb_ser_frame_byte(mb_t *mb, uint_fast8_t byte, uint_fast16_t max);
bool mb_ser_frame_end(mb_t *mb, bool complete);
mb_rx_t mb_ser_receive(mb_t *mb, uint8_t *unit, uint8_t **pdu, uint16_t *len);
bool mb_ser_may_send(mb_t *mb);
void mb_ser_release(mb_t *mb);
void mb_ser_reset(mb_t *mb);
#endif

#endif
