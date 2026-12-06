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

    /* timer */
    bool timer_en;
    uint16_t timeout_50us;
    unsigned timer_close_calls;
    unsigned delay_calls;
    uint16_t last_delay_ms;

    /* tcp */
    uint16_t tcp_port;
    uint8_t tcp_buf[300];
    uint16_t tcp_len;
    unsigned tcp_responses;
    unsigned tcp_close_calls;
    unsigned tcp_disable_calls;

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

void fake_reset(fake_port_t *fp, mb_t *mb, bool port_events);
const mb_port_ops_t *fake_ops_for(const fake_port_t *fp);

void fake_rx(fake_port_t *fp, const uint8_t *data, size_t len);
bool fake_timer_fire(fake_port_t *fp);
bool fake_event_pending(const fake_port_t *fp);

/* Polls while events are pending and drives the transmitter while enabled.
 * Returns the first non-OK status of mb_poll. */
int fake_run(fake_port_t *fp);

void fake_tcp_request(fake_port_t *fp, const uint8_t *adu, size_t len);

#endif
