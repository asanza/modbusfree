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

/* Built-in handlers installed by mb_init(). */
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

/* Compile-time check: MB_FUNC_HANDLERS_MAX must hold the built-in handlers. */
typedef char mb_handler_table_too_small[DEFAULT_HANDLER_COUNT <= MB_FUNC_HANDLERS_MAX ? 1 : -1];

/* ------------------------------- helpers ------------------------------- */

static void release_frame(mb_t *mb)
{
    if (mb->transport->release != NULL)
    {
        mb->transport->release(mb);
    }
}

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
    return p->tcp_init != NULL && p->tcp_get_request != NULL && p->tcp_send_response != NULL;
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
    mb->address = serial ? config->slave_address : MB_TCP_PSEUDO_ADDRESS;
    mb->tx_delay_ms = serial ? config->tx_delay_ms : 0;

    for (size_t i = 0; default_handlers[i].handler != NULL; i++)
    {
        mb->handlers[i].function_code = default_handlers[i].function_code;
        mb->handlers[i].handler = default_handlers[i].handler;
    }

#if MB_FUNC_OTHER_REP_SLAVEID_ENABLED
    mb->slave_id[0] = 0x00;
    mb->slave_id[1] = 0xFF;
    mb->slave_id_len = 2;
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

static mb_err_t execute(mb_t *mb)
{
    uint8_t *pdu = mb->frame;
    uint16_t len = mb->frame_len;
    uint8_t function_code = pdu[MB_PDU_FUNC_OFF];
    mb_exception_t exception = MB_EX_ILLEGAL_FUNCTION;

    if (function_code != MB_FUNC_NONE && (function_code & MB_FUNC_ERROR) == 0)
    {
        for (size_t i = 0; i < MB_FUNC_HANDLERS_MAX; i++)
        {
            if (mb->handlers[i].function_code == function_code)
            {
                exception = mb->handlers[i].handler(mb, pdu, &len);
                break;
            }
        }
    }

    /* Broadcasts are executed but never answered. */
    if (mb->rcv_address == MB_ADDRESS_BROADCAST)
    {
        release_frame(mb);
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
        pdu[len++] = (uint8_t)(function_code | MB_FUNC_ERROR);
        pdu[len++] = (uint8_t)exception;
    }
#if MB_RTU_ENABLED || MB_ASCII_ENABLED
    if (mb->tx_delay_ms != 0)
    {
        mb->port->delay_ms(mb->port_ctx, mb->tx_delay_ms);
    }
#endif
    return mb->transport->send(mb, mb->address, pdu, len);
}

mb_err_t mb_poll(mb_t *mb)
{
    mb_event_t event;
    mb_err_t status = MB_OK;

    if (mb == NULL || mb->state != MB_STATE_ENABLED)
    {
        return MB_EILLSTATE;
    }
    if (!get_event(mb, &event))
    {
        return MB_OK;
    }

    switch (event)
    {
    case MB_EV_READY:
    case MB_EV_FRAME_SENT:
        break;

    case MB_EV_FRAME_RECEIVED:
        status = mb->transport->receive(mb, &mb->rcv_address, &mb->frame, &mb->frame_len);
        if (status != MB_OK ||
            (mb->rcv_address != mb->address && mb->rcv_address != MB_ADDRESS_BROADCAST) ||
            !mb_port_post_event(mb, MB_EV_EXECUTE))
        {
            release_frame(mb);
        }
        break;

    case MB_EV_EXECUTE:
        MB_ASSERT(mb->frame != NULL && mb->frame_len >= MB_PDU_SIZE_MIN);
        status = execute(mb);
        break;

    default:
        break;
    }
    return status;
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

    mb_err_t status = MB_OK;
    mb_enter_critical(mb);
    if (handler != NULL)
    {
        size_t slot = MB_FUNC_HANDLERS_MAX;
        for (size_t i = 0; i < MB_FUNC_HANDLERS_MAX; i++)
        {
            if (mb->handlers[i].function_code == function_code)
            {
                slot = i;
                break;
            }
            if (slot == MB_FUNC_HANDLERS_MAX && mb->handlers[i].function_code == MB_FUNC_NONE)
            {
                slot = i; /* first free slot, unless the code is found later */
            }
        }
        if (slot < MB_FUNC_HANDLERS_MAX)
        {
            mb->handlers[slot].function_code = function_code;
            mb->handlers[slot].handler = handler;
        }
        else
        {
            status = MB_ENORES;
        }
    }
    else
    {
        for (size_t i = 0; i < MB_FUNC_HANDLERS_MAX; i++)
        {
            if (mb->handlers[i].function_code == function_code)
            {
                mb->handlers[i].function_code = MB_FUNC_NONE;
                mb->handlers[i].handler = NULL;
            }
        }
    }
    mb_exit_critical(mb);
    return status;
}

void *mb_get_user(const mb_t *mb)
{
    return mb->user;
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
