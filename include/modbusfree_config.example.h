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

/**
 * @file modbusfree_config.example.h
 * @brief Build configuration of modbusfree, with the default values.
 *
 * With CMake you never edit this file: set the MODBUSFREE_* options instead
 * and the build generates modbusfree_config.h from this template.
 *
 * Without CMake, copy this file to modbusfree_config.h somewhere on the
 * include path, edit the values, and compile the files in src/ with it.
 *
 * The options change the layout of mb_t, so the library and the application
 * must be compiled with the same modbusfree_config.h.
 */
#ifndef MODBUSFREE_CONFIG_H
#define MODBUSFREE_CONFIG_H

/* ----------------------------- transports ------------------------------ */

/** Modbus RTU support.                                CMake: MODBUSFREE_RTU */
#define MB_RTU_ENABLED 1

/** Modbus ASCII support.                            CMake: MODBUSFREE_ASCII */
#define MB_ASCII_ENABLED 1

/** Modbus TCP support.                                CMake: MODBUSFREE_TCP */
#define MB_TCP_ENABLED 0

/** Character timeout for Modbus ASCII in seconds (1..3).
 *                                       CMake: MODBUSFREE_ASCII_TIMEOUT_SEC */
#define MB_ASCII_TIMEOUT_SEC 1

/**
 * Serial I/O (RTU and ASCII) in blocks instead of single characters.
 *
 * 0: the port reports each received character with mb_port_on_rx(), which
 *    reads it with serial_get_byte, and sends one character at a time with
 *    serial_put_byte from mb_port_on_tx_empty().
 * 1: the port hands over received characters in blocks with
 *    mb_port_on_rx_bytes() or mb_port_on_rx_frame(), and sends blocks with
 *    serial_send (DMA, FIFO), reporting their end with mb_port_on_tx_done().
 *                                        CMake: MODBUSFREE_SER_BUFFERED_IO
 */
#define MB_SER_BUFFERED_IO 0

/**
 * RTU without MB_SER_BUFFERED_IO: keep the transmitter enabled after the
 * last byte has been handed to the UART, and switch back to receiving on
 * the next transmitter-empty notification. Use this when the port reports
 * "transmission complete" rather than "transmit register empty", so the
 * final character is not cut off (for example RS-485 direction control).
 *                                   CMake: MODBUSFREE_RTU_TX_COMPLETE_EMPTY
 */
#define MB_RTU_TX_COMPLETE_EMPTY 0

/* ----------------------------- functions ------------------------------- */

/** Size of the per-instance function handler table (1..127).
 *                                           CMake: MODBUSFREE_HANDLERS_MAX */
#define MB_FUNC_HANDLERS_MAX 16

/** Bytes reserved per instance for the Report Slave ID response: slave id,
 * run indicator and additional data (2..251).
 *                                          CMake: MODBUSFREE_SLAVE_ID_SIZE */
#define MB_FUNC_OTHER_REP_SLAVEID_BUF 32

/** FC01 Read Coils.                            CMake: MODBUSFREE_FUNC_FC01 */
#define MB_FUNC_READ_COILS_ENABLED 1

/** FC02 Read Discrete Inputs.                  CMake: MODBUSFREE_FUNC_FC02 */
#define MB_FUNC_READ_DISCRETE_INPUTS_ENABLED 1

/** FC03 Read Holding Registers.                CMake: MODBUSFREE_FUNC_FC03 */
#define MB_FUNC_READ_HOLDING_ENABLED 1

/** FC04 Read Input Registers.                  CMake: MODBUSFREE_FUNC_FC04 */
#define MB_FUNC_READ_INPUT_ENABLED 1

/** FC05 Write Single Coil.                     CMake: MODBUSFREE_FUNC_FC05 */
#define MB_FUNC_WRITE_COIL_ENABLED 1

/** FC06 Write Single Register.                 CMake: MODBUSFREE_FUNC_FC06 */
#define MB_FUNC_WRITE_HOLDING_ENABLED 1

/** FC15 Write Multiple Coils.                  CMake: MODBUSFREE_FUNC_FC15 */
#define MB_FUNC_WRITE_MULTIPLE_COILS_ENABLED 1

/** FC16 Write Multiple Registers.              CMake: MODBUSFREE_FUNC_FC16 */
#define MB_FUNC_WRITE_MULTIPLE_HOLDING_ENABLED 1

/** FC17 Report Slave ID.                       CMake: MODBUSFREE_FUNC_FC17 */
#define MB_FUNC_OTHER_REP_SLAVEID_ENABLED 1

/** FC20 Read File Record.                      CMake: MODBUSFREE_FUNC_FC20 */
#define MB_FUNC_READ_FILE_ENABLED 0

/** FC21 Write File Record.                     CMake: MODBUSFREE_FUNC_FC21 */
#define MB_FUNC_WRITE_FILE_ENABLED 0

/** FC23 Read/Write Multiple Registers.         CMake: MODBUSFREE_FUNC_FC23 */
#define MB_FUNC_READWRITE_HOLDING_ENABLED 1

/* ------------------------------- misc ---------------------------------- */

/** Per-instance counters for mb_get_stats() (44 bytes).
 *                                                  CMake: MODBUSFREE_STATS */
#define MB_STATS_ENABLED 1

/** Internal consistency checks with assert().      CMake: MODBUSFREE_ASSERT */
#define MB_ASSERT_ENABLED 1

#endif /* MODBUSFREE_CONFIG_H */
