/*
 * modbusfree: Modbus RTU/ASCII/TCP server stack for embedded systems.
 *
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Ownership of the serial frame buffer, shared by RTU and ASCII (see the
 * MB_HOLD_* states in mb_internal.h). The transports decode characters into
 * frame bytes and call mb_ser_frame_start/_byte/_end from the receive
 * interrupt; mb_poll() claims and gives back the buffer with the rest.
 */
#include "mb_crc.h"
#include "mb_internal.h"

#if MB_RTU_ENABLED || MB_ASCII_ENABLED

#define SER (mb->io.ser)

/* The frame followed while a request executes. */
enum
{
    SHADOW_NONE,
    SHADOW_IN_FRAME, /* being received */
    SHADOW_BUSY      /* a valid request for us: answer it "busy" */
};

#define RTU_SIZE_MIN 4   /* address + function code + CRC */
#define ASCII_SIZE_MIN 3 /* address + function code + LRC */
#define RTU_SIZE_MAX 256
#define ASCII_SIZE_MAX 255

static bool shadowing(const mb_t *mb)
{
    return SER.hold == MB_HOLD_EXECUTING || SER.hold == MB_HOLD_DRAINING;
}

/* mb_poll() is done with the buffer, or a shadow frame ended while
 * draining: decide what comes next. Returns true if MB_EV_FRAME_RECEIVED
 * must be posted for a busy reply. Interrupts must be excluded. */
static bool settle(mb_t *mb)
{
    switch (SER.shadow)
    {
    case SHADOW_BUSY:
        SER.hold = MB_HOLD_BUSY;
        SER.shadow = SHADOW_NONE;
        return true;
    case SHADOW_IN_FRAME:
        SER.hold = MB_HOLD_DRAINING;
        return false;
    default:
        SER.hold = MB_HOLD_NONE;
        return false;
    }
}

/* ------------------------- receive interrupt ------------------------- */

void mb_ser_frame_start(mb_t *mb)
{
    switch (SER.hold)
    {
    case MB_HOLD_WAITING:
    case MB_HOLD_BUSY:
        /* Not picked up yet, and the master has moved on: drop it and
         * receive the new frame normally. */
        SER.hold = MB_HOLD_NONE;
        MB_COUNT(mb, cancelled);
        break;
    case MB_HOLD_EXECUTING:
        /* Too late to answer the request being executed. */
        SER.interrupted = true;
        break;
    default:
        break;
    }
    if (shadowing(mb))
    {
        SER.shadow = SHADOW_IN_FRAME;
        SER.shadow_len = 0;
        SER.shadow_sum = mb->mode == MB_MODE_RTU ? 0xFFFF : 0;
    }
    else
    {
        SER.rx_pos = 0;
    }
}

bool mb_ser_frame_byte(mb_t *mb, uint_fast8_t byte, uint_fast16_t max)
{
    if (!shadowing(mb))
    {
        if (SER.rx_pos >= max)
        {
            return false;
        }
        SER.buf[SER.rx_pos++] = (uint8_t)byte;
        return true;
    }
    if (SER.shadow != SHADOW_IN_FRAME)
    {
        return true;
    }
    if (SER.shadow_len >= max)
    {
        return false;
    }
    if (SER.shadow_len == 0)
    {
        SER.shadow_addr = (uint8_t)byte;
    }
    else if (SER.shadow_len == 1)
    {
        SER.shadow_fc = (uint8_t)byte;
    }
    SER.shadow_sum = (uint16_t)(mb->mode == MB_MODE_RTU ? mb_crc16_update(SER.shadow_sum, byte)
                                                        : (SER.shadow_sum + byte) & 0xFF);
    SER.shadow_len++;
    return true;
}

bool mb_ser_frame_end(mb_t *mb, bool complete)
{
    if (!shadowing(mb))
    {
        if (!complete)
        {
            return false;
        }
        SER.hold = MB_HOLD_WAITING;
        return mb_port_post_event(mb, MB_EV_FRAME_RECEIVED);
    }

    uint8_t result = SHADOW_NONE;
    if (complete && SER.shadow == SHADOW_IN_FRAME)
    {
        bool rtu = mb->mode == MB_MODE_RTU;
        bool ok = SER.shadow_len >= (rtu ? RTU_SIZE_MIN : ASCII_SIZE_MIN) &&
                  (rtu ? SER.shadow_sum == 0 : (uint8_t)SER.shadow_sum == 0);
        if (!ok)
        {
            MB_COUNT(mb, bus_errors);
        }
        else
        {
            MB_COUNT(mb, bus_messages);
            if (SER.shadow_addr == mb->address)
            {
                result = SHADOW_BUSY;
            }
            else if (SER.shadow_addr == MB_ADDRESS_BROADCAST)
            {
                MB_COUNT(mb, cancelled); /* a broadcast we could not execute */
            }
        }
    }
    SER.shadow = result;
    if (SER.hold == MB_HOLD_DRAINING && settle(mb))
    {
        return mb_port_post_event(mb, MB_EV_FRAME_RECEIVED);
    }
    return false;
}

/* ------------------------------ mb_poll ------------------------------- */

mb_rx_t mb_ser_receive(mb_t *mb, uint8_t *unit, uint8_t **pdu, uint16_t *len)
{
    mb_enter_critical(mb);
    uint8_t hold = SER.hold;
    uint8_t busy_addr = SER.shadow_addr;
    uint8_t busy_fc = SER.shadow_fc;
    if (hold == MB_HOLD_WAITING || hold == MB_HOLD_BUSY)
    {
        SER.hold = MB_HOLD_EXECUTING;
        SER.interrupted = false;
        SER.shadow = SHADOW_NONE;
    }
    mb_exit_critical(mb);

    /* From here on the receive interrupt leaves buf and rx_pos alone. */
    if (hold == MB_HOLD_BUSY)
    {
        SER.buf[0] = busy_addr;
        SER.buf[1] = busy_fc;
        *unit = busy_addr;
        *pdu = &SER.buf[1];
        *len = 1;
        return MB_RX_BUSY;
    }
    if (hold != MB_HOLD_WAITING)
    {
        return MB_RX_NONE;
    }

    uint_fast16_t pos = SER.rx_pos;
    bool rtu = mb->mode == MB_MODE_RTU;
    uint_fast16_t trailer = rtu ? 2 : 1;
    bool ok = rtu ? (pos >= RTU_SIZE_MIN && pos <= RTU_SIZE_MAX && mb_crc16(SER.buf, pos) == 0)
                  : (pos >= ASCII_SIZE_MIN && pos <= ASCII_SIZE_MAX && mb_lrc(SER.buf, pos) == 0);
    if (!ok)
    {
        MB_COUNT_LOCKED(mb, bus_errors);
        mb_ser_release(mb);
        return MB_RX_BAD;
    }
    MB_COUNT_LOCKED(mb, bus_messages);
    *unit = SER.buf[0];
    *pdu = &SER.buf[1];
    *len = (uint16_t)(pos - 1 - trailer);
    return MB_RX_REQUEST;
}

bool mb_ser_may_send(mb_t *mb)
{
    if (SER.interrupted || SER.hold != MB_HOLD_EXECUTING)
    {
        return false;
    }
    SER.hold = MB_HOLD_NONE; /* the receiver is off while we transmit */
    return true;
}

void mb_ser_release(mb_t *mb)
{
    mb_enter_critical(mb);
    bool post = SER.hold == MB_HOLD_EXECUTING && settle(mb);
    mb_exit_critical(mb);
    if (post)
    {
        (void)mb_port_post_event(mb, MB_EV_FRAME_RECEIVED);
    }
}

void mb_ser_reset(mb_t *mb)
{
    SER.hold = MB_HOLD_NONE;
    SER.interrupted = false;
    SER.shadow = SHADOW_NONE;
    SER.rx_pos = 0;
}

#endif
