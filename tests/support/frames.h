/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Reference framing helpers, written independently of the stack so that the
 * tests do not trust the code under test (bitwise CRC instead of tables...).
 */
#ifndef TEST_FRAMES_H
#define TEST_FRAMES_H

#include <stddef.h>
#include <stdint.h>

uint16_t ref_crc16(const uint8_t *data, size_t len);
uint8_t ref_lrc(const uint8_t *data, size_t len);

/* address + pdu + crc (low byte first). Returns frame length. */
size_t rtu_frame(uint8_t address, const uint8_t *pdu, size_t len, uint8_t *out);

/* ':' + hex(address + pdu + lrc) + CR LF. Returns frame length. */
size_t ascii_frame(uint8_t address, const uint8_t *pdu, size_t len, uint8_t *out);

/* Encodes raw bytes as upper case hex. Returns 2 * len. */
size_t ascii_hex(const uint8_t *data, size_t len, uint8_t *out);

/* Decodes an ASCII frame (":....\r\n") into binary bytes (address, pdu,
 * lrc). Returns number of bytes, or -1 if malformed. */
int ascii_decode(const uint8_t *frame, size_t len, uint8_t *out);

/* MBAP header + pdu. */
size_t tcp_adu(uint16_t tid, uint8_t unit, const uint8_t *pdu, size_t len, uint8_t *out);

#endif
