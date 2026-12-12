/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * In-memory port for the tests: a UART, a one-shot timer, a TCP connection
 * and optionally an event queue. One fake_port_t per instance.
 *
 * The fake checks that the stack uses it correctly: characters are only
 * written while the transmitter is enabled, critical sections are balanced
 * and not nested, and so on.
 */
#ifndef TEST_FAKE_PORT_H
#define TEST_FAKE_PORT_H

#include "modbusfree.h"

#include <stddef.h>

typedef struct fake_port
{
    mb_t *mb;
    bool port_events; /* uses fake_ops_events */
    bool buffered;    /* uses fake_ops_buffered: serial_send and on_rx_bytes */

    /* serial */
    bool rx_en, tx_en;
    bool in_rx_isr;
    uint8_t rx_byte;
    uint32_t baud;
    uint8_t data_bits;
    mb_parity_t parity;
    uint8_t stop_bits;
    unsigned serial_init_calls;
    unsigned serial_close_calls;

    /* buffered serial I/O */
    size_t rx_chunk;       /* characters per mb_port_on_rx_bytes call, 0: all */
    bool tx_busy;          /* a serial_send block is in flight */
    unsigned send_calls;   /* serial_send calls */
    uint16_t max_send_len; /* largest block */
    bool fail_send;        /* serial_send returns false */

    /* timer */
    bool timer_en;
    uint16_t timeout_50us;
    unsigned timer_close_calls;
    unsigned delay_calls;
    uint16_t last_delay_ms;

    /* tcp: data from the client not yet taken by the stack */
    uint16_t tcp_port;
    uint8_t tcp_rx[2048];
    size_t tcp_rx_len;
    size_t tcp_chunk; /* bytes per mb_port_on_tcp_data call, 0: all */
    unsigned tcp_responses;
    unsigned tcp_close_calls;
    unsigned tcp_disable_calls;
    unsigned tcp_dropped_connections; /* closed after MB_EIO from the stack */

    /* event queue (port_events only) */
    bool ev_pending;
    mb_event_t ev;

    /* critical sections */
    int critical_depth;
    unsigned critical_sections;

    /* transmitted bytes (serial) or last response (tcp) */
    uint8_t tx[4096];
    size_t txlen;

    /* failure injection */
    bool fail_serial_init;
    bool fail_timer_init;
    bool fail_tcp_init;
    bool fail_tcp_send;
} fake_port_t;

/* Uses the stack's built-in event slot. */
extern const mb_port_ops_t fake_ops;
/* Provides event_post / event_get. */
extern const mb_port_ops_t fake_ops_events;
/* Buffered serial I/O: serial_send instead of put_byte, no get_byte. */
extern const mb_port_ops_t fake_ops_buffered;

/* Byte-mode or buffered serial I/O follows the test flavour (H_BUFFERED_IO)
 * unless fp->buffered is changed before the instance is initialised. */
void fake_reset(fake_port_t *fp, mb_t *mb, bool port_events);
const mb_port_ops_t *fake_ops_for(const fake_port_t *fp);

/* Receives characters: one interrupt per character in byte mode, blocks of
 * rx_chunk characters in buffered mode. */
void fake_rx(fake_port_t *fp, const uint8_t *data, size_t len);
/* Buffered mode: a whole frame through mb_port_on_rx_frame. */
void fake_rx_frame(fake_port_t *fp, const uint8_t *data, size_t len);
bool fake_timer_fire(fake_port_t *fp);
bool fake_event_pending(const fake_port_t *fp);

/* Polls while events are pending and drives the transmitter while enabled
 * (tx-empty interrupts in byte mode, completion of serial_send blocks in
 * buffered mode).
 * Returns the first non-OK status of mb_poll. */
int fake_run(fake_port_t *fp);

/* Data from the TCP client: queued, and offered to the stack in blocks of
 * tcp_chunk bytes until it takes no more. fake_run() offers the rest again
 * after every poll, like a port would. If the stack answers MB_EIO the
 * connection is closed: the queue is dropped and the stack told. */
void fake_tcp_request(fake_port_t *fp, const uint8_t *adu, size_t len);
void fake_tcp_feed(fake_port_t *fp);
/* The client reconnects. */
void fake_tcp_reset(fake_port_t *fp);

#endif
