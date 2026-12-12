/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Test harness interface.
 *
 * The behavioural tests talk to the protocol stack only through this
 * interface: they push raw bytes into the receiver, fire the protocol timer,
 * run the poll loop and look at what came out of the transmitter. The
 * harness implementation owns a fake serial port, a fake timer, a fake TCP
 * port and wires the register callbacks to the register model (model.h).
 *
 * This keeps the tests independent of the API of the stack under test.
 */
#ifndef TEST_HARNESS_H
#define TEST_HARNESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum
{
    H_RTU,
    H_ASCII,
    H_TCP
} h_mode_t;

/* Error codes as returned by the stack (mb_err_t numbering). */
enum
{
    H_OK = 0,
    H_ENOREG = 1,
    H_EINVAL = 2,
    H_EPORTERR = 3,
    H_ENORES = 4,
    H_EIO = 5,
    H_EILLSTATE = 6,
    H_ETIMEDOUT = 7
};

/* Kinds of custom function handlers the tests can register. */
typedef enum
{
    H_HANDLER_NONE,      /* remove the handler for the function code */
    H_HANDLER_A,         /* responds with { fc, 0xA1 } */
    H_HANDLER_B,         /* responds with { fc, 0xB2 } */
    H_HANDLER_EXCEPTION, /* returns exception 0x04 */
    H_HANDLER_DEFAULT    /* the stack's built-in handler for this fc */
} h_handler_t;

#define H_DEFAULT_ADDRESS 0x0A
#define H_DEFAULT_BAUD 19200U

/* ----------------------------- life cycle ------------------------------ */

/* Initialises and enables the stack. For serial modes the startup phase is
 * completed (RTU: the initial t3.5 timer is fired), so the stack is ready to
 * receive a request. Fails the current test on error. */
void h_setup(h_mode_t mode, uint8_t slave_address, uint32_t baud);

/* Same as h_setup but returns the init error instead of failing, and does
 * not enable the stack. */
int h_init_only(h_mode_t mode, uint8_t slave_address, uint32_t baud);
int h_enable(void);
int h_disable(void);
int h_close(void);
int h_poll(void);

/* Disables and closes the stack (ignoring errors). */
void h_teardown(void);

h_mode_t h_mode(void);
uint8_t h_slave_address(void);

/* ------------------------------- serial -------------------------------- */

/* Feeds bytes to the receiver interrupt handler, one by one. */
void h_rx_bytes(const uint8_t *data, size_t len);

/* Delivers characters even though the stack has the receiver disabled: a
 * port that breaks the contract (an RS-485 echo, for example). */
void h_rx_bytes_while_disabled(const uint8_t *data, size_t len);

/* Calls the timer-expired handler if the timer is enabled.
 * Returns true if the timer was enabled. */
bool h_timer_fire(void);
bool h_timer_enabled(void);
uint32_t h_timer_timeout_50us(void);

bool h_serial_rx_enabled(void);
bool h_serial_tx_enabled(void);
uint32_t h_serial_baud(void);
uint8_t h_serial_data_bits(void);
int h_serial_parity(void); /* 0 none, 1 odd, 2 even */
uint8_t h_serial_stop_bits(void);
unsigned h_serial_close_calls(void);

/* ----------------------------- event loop ------------------------------ */

/* Runs mb_poll while events are pending and drives the transmitter while it
 * is enabled. Returns the first non-OK status returned by poll, or H_OK. */
int h_run(void);

bool h_event_pending(void);

/* Bytes written by the transmitter since the last h_tx_clear. */
const uint8_t *h_tx_data(void);
size_t h_tx_len(void);
void h_tx_clear(void);

/* --------------------------------- TCP ---------------------------------- */

/* Data from the TCP client, offered to the stack like a port would (in
 * blocks, the rest again after each poll). */
void h_tcp_request(const uint8_t *adu, size_t len);
/* Bytes from the client the stack has not taken yet. */
size_t h_tcp_pending(void);
/* Connections closed because the stack said the data was not Modbus. */
unsigned h_tcp_dropped_connections(void);
/* The client reconnects. */
void h_tcp_reset(void);
/* Unit id given to the next h_setup()/h_init_only() (mb_config_t.tcp_unit_id);
 * h_teardown() sets it back to 0. */
void h_tcp_unit_id(uint8_t id);
/* Bytes per mb_port_on_tcp_data() call (0: all at once). */
void h_tcp_chunk(size_t n);

/* Number of responses sent by the TCP port; the last one is in h_tx_data. */
unsigned h_tcp_responses(void);

/* -------------------------- request / response -------------------------- */

/* Sends a request PDU to `address` using the framing of the current mode,
 * runs the stack and returns the response PDU length (copied to rsp), or
 * -1 if there was no response. Framing of the response (CRC, LRC, MBAP, the
 * address echo) is verified and fails the test if wrong. */
int h_transact(uint8_t address, const uint8_t *pdu, size_t len, uint8_t *rsp, size_t cap);

/* --------------------- requests seen by the callbacks -------------------- */

/* Mirrors mb_table_t. */
enum
{
    H_TABLE_NONE,
    H_TABLE_COILS,
    H_TABLE_DISCRETE,
    H_TABLE_INPUT,
    H_TABLE_HOLDING,
    H_TABLE_FILE
};

/* An mb_request_t as a callback, authorize() or a handler saw it. */
typedef struct
{
    uint8_t function_code;
    uint8_t unit;
    bool broadcast;
    int table;
    int write;
    uint16_t address;
    uint16_t count;
    uint16_t file;
} h_request_t;

/* The last data access a callback was asked for. */
const h_request_t *h_last_access(void);

/* authorize() is installed and logs every call (the last 8 are kept). It
 * answers `code` (an H_E* error) for accesses to `table` (-1: any) in
 * direction `write` (-1: any), and H_OK otherwise. h_setup() clears the
 * rule. */
void h_deny(int table, int write, int code);
unsigned h_authorize_calls(void);
const h_request_t *h_authorize_log(unsigned i);

/* The request the last custom handler saw. */
const h_request_t *h_handler_request(void);

/* Runs `fn` inside the next data callback, while a request executes: to
 * deliver characters or timer interrupts at that moment. */
void h_during_next_callback(void (*fn)(void));

/* Counters (mb_get_stats); order as in mb_stats_t. */
typedef struct
{
    uint32_t bus_messages, bus_errors, exceptions, server_messages, no_responses, busy, overruns,
        cancelled, dropped, denied, port_errors;
} h_stats_t;
h_stats_t h_stats(void);
void h_clear_stats(void);

/* ------------------------------ API calls ------------------------------- */

int h_set_slave_id(uint8_t id, bool running, const uint8_t *extra, uint16_t extra_len);
int h_register_handler(uint8_t function_code, h_handler_t kind);

/* Number of times the custom handlers were invoked. */
unsigned h_handler_calls(void);

#endif
