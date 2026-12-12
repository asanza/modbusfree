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

/* Built-in handlers, in flash. Each instance can switch them off one by one
 * (mb_t.builtin_off, one bit per entry) and override them in its RAM table. */
static const struct
{
    uint8_t function_code;
    mb_handler_t handler;
} default_handlers[] = {
#if MB_FUNC_OTHER_REP_SLAVEID_ENABLED
    {MB_FUNC_OTHER_REPORT_SLAVEID, mb_func_report_slave_id},
#endif
#if MB_FUNC_READ_INPUT_ENABLED
    {MB_FUNC_READ_INPUT_REGISTER, mb_func_read_input_registers},
#endif
#if MB_FUNC_READ_HOLDING_ENABLED
    {MB_FUNC_READ_HOLDING_REGISTER, mb_func_read_holding_registers},
#endif
#if MB_FUNC_WRITE_MULTIPLE_HOLDING_ENABLED
    {MB_FUNC_WRITE_MULTIPLE_REGISTERS, mb_func_write_multiple_holding_registers},
#endif
#if MB_FUNC_WRITE_HOLDING_ENABLED
    {MB_FUNC_WRITE_REGISTER, mb_func_write_holding_register},
#endif
#if MB_FUNC_READWRITE_HOLDING_ENABLED
    {MB_FUNC_READWRITE_MULTIPLE_REGISTERS, mb_func_read_write_multiple_holding_registers},
#endif
#if MB_FUNC_READ_COILS_ENABLED
    {MB_FUNC_READ_COILS, mb_func_read_coils},
#endif
#if MB_FUNC_WRITE_COIL_ENABLED
    {MB_FUNC_WRITE_SINGLE_COIL, mb_func_write_coil},
#endif
#if MB_FUNC_WRITE_MULTIPLE_COILS_ENABLED
    {MB_FUNC_WRITE_MULTIPLE_COILS, mb_func_write_multiple_coils},
#endif
#if MB_FUNC_READ_DISCRETE_INPUTS_ENABLED
    {MB_FUNC_READ_DISCRETE_INPUTS, mb_func_read_discrete_inputs},
#endif
#if MB_FUNC_WRITE_FILE_ENABLED
    {MB_FUNC_WRITE_FILE_RECORD, mb_func_write_file_record},
#endif
#if MB_FUNC_READ_FILE_ENABLED
    {MB_FUNC_READ_FILE_RECORD, mb_func_read_file_record},
#endif
    /* keeps the array non-empty when every function is disabled */
    {MB_FUNC_NONE, NULL},
};

#define DEFAULT_HANDLER_COUNT (sizeof(default_handlers) / sizeof(default_handlers[0]) - 1)

/* Compile-time check: mb_t.builtin_off has a bit for every built-in handler. */
typedef char mb_builtin_mask_too_small[DEFAULT_HANDLER_COUNT <= 16 ? 1 : -1];

/* Index of the built-in handler for `function_code`, or of the terminating
 * entry (handler NULL) if there is none. */
static size_t find_builtin(uint8_t function_code)
{
    size_t i = 0;
    while (default_handlers[i].handler != NULL &&
           default_handlers[i].function_code != function_code)
    {
        i++;
    }
    return i;
}

/* Index of the custom handler for `function_code`, or MB_FUNC_HANDLERS_MAX. */
static size_t find_custom(const mb_t *mb, uint8_t function_code)
{
#if MB_FUNC_HANDLERS_MAX > 0
    for (size_t i = 0; i < MB_FUNC_HANDLERS_MAX; i++)
    {
        if (mb->handler_codes[i] == function_code)
        {
            return i;
        }
    }
#else
    (void)mb;
    (void)function_code;
#endif
    return MB_FUNC_HANDLERS_MAX;
}

/* ------------------------------- helpers ------------------------------- */

#if MB_RTU_ENABLED || MB_ASCII_ENABLED
static bool serial_ops_complete(const mb_port_ops_t *p)
{
    return p->serial_init != NULL && p->serial_enable != NULL &&
           (p->serial_put_byte != NULL || p->serial_send != NULL) && p->timer_init != NULL &&
           p->timer_enable != NULL && p->timer_disable != NULL;
}
#endif

#if MB_TCP_ENABLED
static bool tcp_ops_complete(const mb_port_ops_t *p)
{
    return p->tcp_init != NULL && p->tcp_send != NULL;
}
#endif

static bool get_event(mb_t *mb, mb_event_t *event)
{
    if (mb->port->event_get != NULL)
    {
        return mb->port->event_get(mb->port_ctx, event);
    }
    bool pending;
    mb_enter_critical(mb);
    pending = mb->ev_pending;
    if (pending)
    {
        *event = (mb_event_t)mb->ev;
        mb->ev_pending = false;
    }
    mb_exit_critical(mb);
    return pending;
}

mb_exception_t mb_error_to_exception(mb_err_t error)
{
    switch (error)
    {
    case MB_OK:
        return MB_EX_NONE;
    case MB_ENOREG:
        return MB_EX_ILLEGAL_DATA_ADDRESS;
    case MB_ETIMEDOUT:
        return MB_EX_SLAVE_BUSY;
    default:
        return MB_EX_SLAVE_DEVICE_FAILURE;
    }
}

mb_data_cb_t mb_data_callback(const mb_t *mb, mb_table_t table)
{
    const mb_callbacks_t *cb = mb->callbacks;
    if (cb == NULL)
    {
        return NULL;
    }
    switch (table)
    {
    case MB_TABLE_COILS:
        return cb->coils;
    case MB_TABLE_DISCRETE:
        return cb->discrete;
    case MB_TABLE_INPUT:
        return cb->input;
    case MB_TABLE_HOLDING:
        return cb->holding;
    case MB_TABLE_FILE:
        return cb->file;
    default:
        return NULL;
    }
}

mb_exception_t mb_authorize(mb_t *mb, const mb_request_t *req)
{
    if (mb->callbacks == NULL || mb->callbacks->authorize == NULL)
    {
        return MB_EX_NONE;
    }
    mb_err_t status = mb->callbacks->authorize(mb->user, req);
    if (status == MB_OK)
    {
        return MB_EX_NONE;
    }
    MB_COUNT_LOCKED(mb, denied);
    return mb_error_to_exception(status);
}

mb_exception_t mb_access(mb_t *mb, const mb_request_t *req, uint8_t *buf)
{
    mb_data_cb_t cb = mb_data_callback(mb, req->table);
    if (cb == NULL)
    {
        return MB_EX_ILLEGAL_FUNCTION;
    }
    return mb_error_to_exception(cb(mb->user, req, buf));
}

/* ------------------------------ life cycle ----------------------------- */

mb_err_t mb_init(mb_t *mb, const mb_config_t *config)
{
    if (mb == NULL)
    {
        return MB_EINVAL;
    }
    /* A failed init leaves the instance "not initialised". */
    memset(mb, 0, sizeof(*mb));
    if (config == NULL || config->port == NULL)
    {
        return MB_EINVAL;
    }
    const mb_port_ops_t *port = config->port;
    if ((port->event_post == NULL) != (port->event_get == NULL))
    {
        return MB_EINVAL;
    }

    const mb_transport_t *transport = NULL;
    bool serial = false;
    switch (config->mode)
    {
#if MB_RTU_ENABLED
    case MB_MODE_RTU:
        transport = &mb_rtu_transport;
        serial = true;
        break;
#endif
#if MB_ASCII_ENABLED
    case MB_MODE_ASCII:
        transport = &mb_ascii_transport;
        serial = true;
        break;
#endif
#if MB_TCP_ENABLED
    case MB_MODE_TCP:
        transport = &mb_tcp_transport;
        break;
#endif
    default:
        return MB_EINVAL;
    }

#if MB_RTU_ENABLED || MB_ASCII_ENABLED
    if (serial &&
        (config->slave_address < MB_ADDRESS_MIN || config->slave_address > MB_ADDRESS_MAX ||
         config->baud_rate == 0 || config->parity > MB_PAR_EVEN || config->stop_bits > 2 ||
         !serial_ops_complete(port) || (config->tx_delay_ms != 0 && port->delay_ms == NULL)))
    {
        return MB_EINVAL;
    }
#endif
#if MB_TCP_ENABLED
    if (!serial && !tcp_ops_complete(port))
    {
        return MB_EINVAL;
    }
#endif

    mb->port = port;
    mb->port_ctx = config->port_ctx;
    mb->callbacks = config->callbacks;
    mb->user = config->user;
    mb->mode = (uint8_t)config->mode;
    mb->address = serial ? config->slave_address : config->tcp_unit_id;
    mb->tx_delay_ms = serial ? config->tx_delay_ms : 0;

#if MB_FUNC_OTHER_REP_SLAVEID_ENABLED
    static const uint8_t default_slave_id[] = {0x00, 0xFF}; /* id 0, running */
    mb->slave_id = default_slave_id;
    mb->slave_id_len = sizeof(default_slave_id);
#endif

    mb_err_t status = transport->init(mb, config);
    if (status != MB_OK)
    {
        return status;
    }
    mb->transport = transport;
    mb->state = MB_STATE_DISABLED;
    return MB_OK;
}

mb_err_t mb_enable(mb_t *mb)
{
    if (mb == NULL || mb->state != MB_STATE_DISABLED)
    {
        return MB_EILLSTATE;
    }
    mb->state = MB_STATE_ENABLED;
    mb->transport->start(mb);
    return MB_OK;
}

mb_err_t mb_disable(mb_t *mb)
{
    if (mb == NULL)
    {
        return MB_EILLSTATE;
    }
    switch (mb->state)
    {
    case MB_STATE_ENABLED:
        mb->transport->stop(mb);
        mb->state = MB_STATE_DISABLED;
        return MB_OK;
    case MB_STATE_DISABLED:
        return MB_OK;
    default:
        return MB_EILLSTATE;
    }
}

mb_err_t mb_close(mb_t *mb)
{
    if (mb == NULL || mb->state != MB_STATE_DISABLED)
    {
        return MB_EILLSTATE;
    }
    mb->transport->close(mb);
    mb->transport = NULL;
    mb->state = MB_STATE_NOT_INITIALIZED;
    return MB_OK;
}

/* -------------------------------- poll --------------------------------- */

static mb_err_t respond(mb_t *mb, uint8_t *pdu, uint16_t len)
{
#if MB_RTU_ENABLED || MB_ASCII_ENABLED
    if (mb->tx_delay_ms != 0)
    {
        mb->port->delay_ms(mb->port_ctx, mb->tx_delay_ms);
    }
#endif
    return mb->transport->send(mb, pdu, len);
}

static mb_handler_t find_handler(const mb_t *mb, uint8_t function_code)
{
    if (function_code == MB_FUNC_NONE || (function_code & MB_FUNC_ERROR) != 0)
    {
        return NULL;
    }
#if MB_FUNC_HANDLERS_MAX > 0
    size_t custom = find_custom(mb, function_code);
    if (custom < MB_FUNC_HANDLERS_MAX)
    {
        return mb->handler_fns[custom];
    }
#endif
    size_t builtin = find_builtin(function_code);
    if (default_handlers[builtin].handler != NULL && (mb->builtin_off & (1u << builtin)) == 0)
    {
        return default_handlers[builtin].handler;
    }
    return NULL;
}

/* Receives, checks, executes and answers one frame. The transport keeps the
 * frame buffer from the receiver from the moment it is claimed until it is
 * sent or released, so what runs is what was checked. */
static mb_err_t process_frame(mb_t *mb)
{
    uint8_t unit = 0;
    uint8_t *pdu = NULL;
    uint16_t len = 0;

    mb_rx_t rx = mb->transport->receive(mb, &unit, &pdu, &len);
    switch (rx)
    {
    case MB_RX_NONE:
        return MB_OK;
    case MB_RX_BAD:
        return MB_EIO;
    case MB_RX_REQUEST:
    case MB_RX_REJECT:
    default:
        break;
    }

    bool serial = mb->mode != MB_MODE_TCP;
    mb_request_t req;
    memset(&req, 0, sizeof(req));
    req.function_code = pdu[MB_PDU_FUNC_OFF];
    req.unit = unit;
    req.broadcast = serial && unit == MB_ADDRESS_BROADCAST;
    bool addressed =
        serial ? (unit == mb->address || req.broadcast) : (mb->address == 0 || unit == mb->address);
    if (!addressed)
    {
        mb->transport->release(mb);
        return MB_OK;
    }
    MB_COUNT_LOCKED(mb, server_messages);

    mb_exception_t exception = MB_EX_ILLEGAL_FUNCTION;
    if (rx == MB_RX_REJECT)
    {
        /* Not executed: the transport decided the exception (a serial
         * reject is never a broadcast). */
        exception = (mb_exception_t)pdu[1];
    }
    else
    {
        mb_handler_t handler = find_handler(mb, req.function_code);
        if (handler != NULL)
        {
            exception = handler(mb, &req, pdu, &len);
        }
    }

    /* Broadcasts are executed but never answered. */
    if (req.broadcast)
    {
        MB_COUNT_LOCKED(mb, no_responses);
        mb->transport->release(mb);
        return MB_OK;
    }

    if (exception == MB_EX_NONE && (len < MB_PDU_SIZE_MIN || len > MB_PDU_SIZE_MAX))
    {
        /* A handler produced an impossible response. */
        exception = MB_EX_SLAVE_DEVICE_FAILURE;
    }
    if (exception != MB_EX_NONE)
    {
        len = 0;
        pdu[len++] = (uint8_t)(req.function_code | MB_FUNC_ERROR);
        pdu[len++] = (uint8_t)exception;
        MB_COUNT_LOCKED(mb, exceptions);
        if (exception == MB_EX_SLAVE_BUSY)
        {
            MB_COUNT_LOCKED(mb, busy);
        }
    }
    return respond(mb, pdu, len);
}

mb_err_t mb_poll(mb_t *mb)
{
    mb_event_t event;

    if (mb == NULL || mb->state != MB_STATE_ENABLED)
    {
        return MB_EILLSTATE;
    }
    if (!get_event(mb, &event))
    {
        return MB_OK;
    }
    if (event == MB_EV_FRAME_RECEIVED)
    {
        return process_frame(mb);
    }
    return MB_OK; /* MB_EV_READY, MB_EV_FRAME_SENT */
}

bool mb_event_pending(const mb_t *mb)
{
    if (mb->port != NULL && mb->port->event_get != NULL)
    {
        return true;
    }
    return mb->ev_pending;
}

/* ------------------------------ handlers ------------------------------- */

mb_err_t mb_register_handler(mb_t *mb, uint8_t function_code, mb_handler_t handler)
{
    if (mb == NULL || mb->port == NULL || function_code == MB_FUNC_NONE ||
        (function_code & MB_FUNC_ERROR) != 0)
    {
        return MB_EINVAL;
    }

    size_t builtin = find_builtin(function_code);
    bool has_builtin = default_handlers[builtin].handler != NULL;
    bool is_builtin = has_builtin && default_handlers[builtin].handler == handler;
    /* A custom slot only for a handler that is not the code's own built-in. */
    bool custom_needed = handler != NULL && !is_builtin;

    mb_err_t status = MB_OK;
    mb_enter_critical(mb);
    size_t custom = find_custom(mb, function_code);
    if (custom == MB_FUNC_HANDLERS_MAX && custom_needed)
    {
        custom = find_custom(mb, MB_FUNC_NONE); /* a free slot */
        if (custom == MB_FUNC_HANDLERS_MAX)
        {
            status = MB_ENORES;
        }
    }
    if (status == MB_OK)
    {
#if MB_FUNC_HANDLERS_MAX > 0
        if (custom < MB_FUNC_HANDLERS_MAX)
        {
            mb->handler_codes[custom] = custom_needed ? function_code : (uint8_t)MB_FUNC_NONE;
            mb->handler_fns[custom] = custom_needed ? handler : NULL;
        }
#endif
        if (has_builtin)
        {
            /* Off when removed; a replacement lives in the custom table. */
            uint16_t bit = (uint16_t)(1u << builtin);
            mb->builtin_off =
                (uint16_t)(handler == NULL ? mb->builtin_off | bit : mb->builtin_off & ~bit);
        }
    }
    mb_exit_critical(mb);
    return status;
}

void *mb_get_user(const mb_t *mb)
{
    return mb->user;
}

/* ------------------------------- counters ------------------------------ */

#if MB_STATS_ENABLED
void mb_count_locked(mb_t *mb, uint16_t *counter)
{
    mb_enter_critical(mb);
    (*counter)++;
    mb_exit_critical(mb);
}
#endif

void mb_get_stats(mb_t *mb, mb_stats_t *stats)
{
    if (stats == NULL)
    {
        return;
    }
    memset(stats, 0, sizeof(*stats));
#if MB_STATS_ENABLED
    if (mb == NULL || mb->port == NULL)
    {
        return;
    }
    mb_enter_critical(mb);
    *stats = mb->stats;
    mb_exit_critical(mb);
#else
    (void)mb;
#endif
}

void mb_clear_stats(mb_t *mb)
{
#if MB_STATS_ENABLED
    if (mb == NULL || mb->port == NULL)
    {
        return;
    }
    mb_enter_critical(mb);
    memset(&mb->stats, 0, sizeof(mb->stats));
    mb_exit_critical(mb);
#else
    (void)mb;
#endif
}

/* ------------------------------ port entry ----------------------------- */

#if MB_RTU_ENABLED || MB_ASCII_ENABLED
bool mb_port_on_rx(mb_t *mb)
{
    if (mb->transport == NULL || mb->transport->on_rx_bytes == NULL ||
        mb->port->serial_get_byte == NULL)
    {
        return false;
    }
    uint8_t byte = 0;
    /* Always read the character, even if it is going to be dropped. */
    (void)mb->port->serial_get_byte(mb->port_ctx, &byte);
    return mb->transport->on_rx_bytes(mb, &byte, 1, false);
}

bool mb_port_on_rx_bytes(mb_t *mb, const uint8_t *data, uint16_t len)
{
    if (mb->transport == NULL || mb->transport->on_rx_bytes == NULL || data == NULL || len == 0)
    {
        return false;
    }
    return mb->transport->on_rx_bytes(mb, data, len, false);
}

bool mb_port_on_rx_frame(mb_t *mb, const uint8_t *data, uint16_t len)
{
    if (mb->transport == NULL || mb->transport->on_rx_bytes == NULL || (data == NULL && len != 0))
    {
        return false;
    }
    return mb->transport->on_rx_bytes(mb, data, len, true);
}

bool mb_port_on_tx_empty(mb_t *mb)
{
    /* Byte mode only: a port with serial_send reports mb_port_on_tx_done. */
    if (mb->transport == NULL || mb->transport->on_tx_empty == NULL ||
        mb->port->serial_send != NULL)
    {
        return false;
    }
    return mb->transport->on_tx_empty(mb);
}

bool mb_port_on_tx_done(mb_t *mb)
{
    if (mb->transport == NULL || mb->transport->on_tx_done == NULL || mb->port->serial_send == NULL)
    {
        return false;
    }
    return mb->transport->on_tx_done(mb);
}

bool mb_port_on_timer(mb_t *mb)
{
    if (mb->transport == NULL || mb->transport->on_timer == NULL)
    {
        return false;
    }
    return mb->transport->on_timer(mb);
}
#endif

bool mb_port_post_event(mb_t *mb, mb_event_t event)
{
    if (mb->port == NULL)
    {
        return false;
    }
    if (mb->port->event_post != NULL)
    {
        return mb->port->event_post(mb->port_ctx, event);
    }
    mb->ev = (uint8_t)event;
    mb->ev_pending = true;
    return true;
}
