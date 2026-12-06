/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Register model used as the "application" behind the stack in tests.
 *
 * Addresses passed to the callbacks are 1-based (protocol address + 1), which
 * is the convention inherited from FreeModbus. Each table covers callback addresses
 * [1, 1 + size). Requests outside that range return MB_ENOREG.
 */
#ifndef TEST_MODEL_H
#define TEST_MODEL_H

#include <stdbool.h>
#include <stdint.h>

#define M_HOLDING_N 300
#define M_INPUT_N 300
#define M_COILS_N 2100
#define M_DISCRETE_N 2100
#define M_FILES_N 4
#define M_FILE_RECORDS_N 200

typedef enum
{
    M_CALL_NONE,
    M_CALL_INPUT,
    M_CALL_HOLDING,
    M_CALL_COILS,
    M_CALL_DISCRETE,
    M_CALL_FILE
} m_call_kind_t;

typedef struct
{
    m_call_kind_t kind;
    uint16_t address;
    uint16_t count;
    int write; /* 1 for MB_REG_WRITE */
    uint16_t file;
} m_call_t;

typedef struct
{
    uint16_t holding[M_HOLDING_N];
    uint16_t input[M_INPUT_N];
    bool coils[M_COILS_N];
    bool discrete[M_DISCRETE_N];
    uint16_t files[M_FILES_N][M_FILE_RECORDS_N];

    /* Call log. */
    unsigned calls;
    m_call_t last;
    m_call_t log[8];

    /* When non-zero the next callbacks of `fail_kind` return this code. */
    m_call_kind_t fail_kind;
    int fail_code;
} model_t;

/* Resets the model: registers get a recognisable pattern
 * (holding[i] = 0x1000 + i, input[i] = 0x2000 + i, coils[i] = i % 3 == 0,
 * discrete[i] = i % 5 == 0, files[f][r] = (f << 12) | r). */
void model_reset(model_t *m);

/* The callbacks, independent of the stack API. `write` is 1 for writes.
 * Return values are stack error codes (0 ok, 1 ENOREG, ...). */
int model_input(model_t *m, uint8_t *buf, uint16_t address, uint16_t n);
int model_holding(model_t *m, uint8_t *buf, uint16_t address, uint16_t n, int write);
int model_coils(model_t *m, uint8_t *buf, uint16_t address, uint16_t n, int write);
int model_discrete(model_t *m, uint8_t *buf, uint16_t address, uint16_t n);
int model_file(model_t *m, uint8_t *buf, uint16_t file, uint16_t record, uint16_t n, int write);

/* The model used by the single-instance harness. */
extern model_t g_model;

#endif
