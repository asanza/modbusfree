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
/* Largest frame stored: address + MB_PDU_SIZE_MAX + checksum. */
#define RTU_STORE_MAX (MB_PDU_SIZE_MAX + 3)
#define ASCII_STORE_MAX (MB_PDU_SIZE_MAX + 2)

#if RTU_STORE_MAX > MB_SER_BUF_SIZE || ASCII_STORE_MAX > MB_SER_BUF_SIZE
#error "serial buffer too small"
#endif

static uint16_t store_max(const mb_t *mb)
{
    return mb->mode == MB_MODE_RTU ? RTU_STORE_MAX : ASCII_STORE_MAX;
}

/* The running checksum (io.ser.shadow_*) of the frame that just ended is
 * good. */
static bool checksum_ok(const mb_t *mb)
{
    bool rtu = mb->mode == MB_MODE_RTU;
    return SER.shadow_len >= (rtu ? RTU_SIZE_MIN : ASCII_SIZE_MIN) &&
           (rtu ? SER.shadow_sum == 0 : (uint8_t)SER.shadow_sum == 0);
}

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
        SER.hold = MB_HOLD_REJECT;
        SER.reject = MB_EX_SLAVE_BUSY;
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
    case MB_HOLD_REJECT:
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
    }
    else
    {
        SER.rx_pos = 0;
    }
    SER.shadow_len = 0;
    SER.shadow_sum = mb->mode == MB_MODE_RTU ? 0xFFFF : 0;
}

bool mb_ser_frame_byte(mb_t *mb, uint8_t byte, uint16_t max)
{
    bool store = !shadowing(mb);
    if (!store && SER.shadow != SHADOW_IN_FRAME)
    {
        return true;
    }
    uint16_t len = SER.shadow_len;
    /* An overrun is counted once, when the frame first stops fitting. */
    bool overrun_counted = store && SER.rx_pos < len;
    if (len >= max)
    {
        if (!overrun_counted)
        {
            MB_COUNT(mb, overruns);
        }
        return false;
    }
    if (store)
    {
        if (SER.rx_pos < store_max(mb))
        {
            SER.buf[SER.rx_pos++] = byte;
        }
        else if (!overrun_counted)
        {
            MB_COUNT(mb, overruns);
        }
    }
    if (len == 0)
    {
        SER.shadow_addr = byte;
    }
    else if (len == 1)
    {
        SER.shadow_fc = byte;
    }
    SER.shadow_sum = mb->mode == MB_MODE_RTU ? mb_crc16_update(SER.shadow_sum, byte)
                                             : (uint16_t)(uint8_t)(SER.shadow_sum + byte);
    SER.shadow_len = (uint16_t)(len + 1);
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
        if (SER.rx_pos == SER.shadow_len)
        {
            SER.hold = MB_HOLD_WAITING;
            return mb_port_post_event(mb, MB_EV_FRAME_RECEIVED);
        }
        /* Too long for the buffer (MB_PDU_SIZE_MAX below the protocol's):
         * a valid request for us is answered with exception 03. */
        if (!checksum_ok(mb))
        {
            MB_COUNT(mb, bus_errors);
            return false;
        }
        MB_COUNT(mb, bus_messages);
        if (SER.shadow_addr == MB_ADDRESS_BROADCAST)
        {
            MB_COUNT(mb, server_messages);
            MB_COUNT(mb, no_responses);
        }
        if (SER.shadow_addr != mb->address)
        {
            return false;
        }
        SER.hold = MB_HOLD_REJECT;
        SER.reject = MB_EX_ILLEGAL_DATA_VALUE;
        return mb_port_post_event(mb, MB_EV_FRAME_RECEIVED);
    }

    uint8_t result = SHADOW_NONE;
    if (complete && SER.shadow == SHADOW_IN_FRAME)
    {
        bool ok = checksum_ok(mb);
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
    uint8_t reject_addr = SER.shadow_addr;
    uint8_t reject_fc = SER.shadow_fc;
    uint8_t reject = SER.reject;
    if (hold == MB_HOLD_WAITING || hold == MB_HOLD_REJECT)
    {
        SER.hold = MB_HOLD_EXECUTING;
        SER.interrupted = false;
        SER.shadow = SHADOW_NONE;
    }
    mb_exit_critical(mb);

    /* From here on the receive interrupt leaves buf and rx_pos alone. */
    if (hold == MB_HOLD_REJECT)
    {
        SER.buf[0] = reject_addr;
        SER.buf[1] = reject_fc;
        SER.buf[2] = reject;
        *unit = reject_addr;
        *pdu = &SER.buf[1];
        *len = 2;
        return MB_RX_REJECT;
    }
    if (hold != MB_HOLD_WAITING)
    {
        return MB_RX_NONE;
    }

    uint16_t pos = SER.rx_pos;
    bool rtu = mb->mode == MB_MODE_RTU;
    uint16_t trailer = rtu ? 2 : 1;
    bool ok = rtu ? (pos >= RTU_SIZE_MIN && pos <= RTU_STORE_MAX && mb_crc16(SER.buf, pos) == 0)
                  : (pos >= ASCII_SIZE_MIN && pos <= ASCII_STORE_MAX && mb_lrc(SER.buf, pos) == 0);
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
