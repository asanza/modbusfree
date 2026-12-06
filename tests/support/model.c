/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 */
#include "model.h"

#include <string.h>

model_t g_model;

void model_reset(model_t *m)
{
    memset(m, 0, sizeof(*m));
    for (int i = 0; i < M_HOLDING_N; i++)
    {
        m->holding[i] = (uint16_t)(0x1000 + i);
    }
    for (int i = 0; i < M_INPUT_N; i++)
    {
        m->input[i] = (uint16_t)(0x2000 + i);
    }
    for (int i = 0; i < M_COILS_N; i++)
    {
        m->coils[i] = (i % 3) == 0;
    }
    for (int i = 0; i < M_DISCRETE_N; i++)
    {
        m->discrete[i] = (i % 5) == 0;
    }
    for (int f = 0; f < M_FILES_N; f++)
    {
        for (int r = 0; r < M_FILE_RECORDS_N; r++)
        {
            m->files[f][r] = (uint16_t)((f << 12) | r);
        }
    }
}

static int log_call(model_t *m, m_call_kind_t kind, uint16_t address, uint16_t n, int write,
                    uint16_t file)
{
    m_call_t c = {kind, address, n, write, file};
    m->log[m->calls % 8] = c;
    m->last = c;
    m->calls++;
    if (m->fail_kind == kind && m->fail_code != 0)
    {
        return m->fail_code;
    }
    return 0;
}

static bool in_range(uint16_t address, uint16_t n, int size)
{
    /* 1-based addresses; [address, address + n) must lie within [1, size]. */
    return address >= 1 && (long)address + n - 1 <= size;
}

int model_input(model_t *m, uint8_t *buf, uint16_t address, uint16_t n)
{
    int rc = log_call(m, M_CALL_INPUT, address, n, 0, 0);
    if (rc != 0)
    {
        return rc;
    }
    if (!in_range(address, n, M_INPUT_N))
    {
        return 1;
    }
    for (uint16_t i = 0; i < n; i++)
    {
        uint16_t v = m->input[address - 1 + i];
        *buf++ = (uint8_t)(v >> 8);
        *buf++ = (uint8_t)(v & 0xFF);
    }
    return 0;
}

int model_holding(model_t *m, uint8_t *buf, uint16_t address, uint16_t n, int write)
{
    int rc = log_call(m, M_CALL_HOLDING, address, n, write, 0);
    if (rc != 0)
    {
        return rc;
    }
    if (!in_range(address, n, M_HOLDING_N))
    {
        return 1;
    }
    for (uint16_t i = 0; i < n; i++)
    {
        uint16_t *r = &m->holding[address - 1 + i];
        if (write)
        {
            *r = (uint16_t)((buf[0] << 8) | buf[1]);
        }
        else
        {
            buf[0] = (uint8_t)(*r >> 8);
            buf[1] = (uint8_t)(*r & 0xFF);
        }
        buf += 2;
    }
    return 0;
}

int model_coils(model_t *m, uint8_t *buf, uint16_t address, uint16_t n, int write)
{
    int rc = log_call(m, M_CALL_COILS, address, n, write, 0);
    if (rc != 0)
    {
        return rc;
    }
    if (!in_range(address, n, M_COILS_N))
    {
        return 1;
    }
    if (!write)
    {
        /* Only touch the bytes that belong to the response. */
        memset(buf, 0, (size_t)((n + 7) / 8));
    }
    for (uint16_t i = 0; i < n; i++)
    {
        bool *c = &m->coils[address - 1 + i];
        uint8_t mask = (uint8_t)(1u << (i % 8));
        if (write)
        {
            *c = (buf[i / 8] & mask) != 0;
        }
        else if (*c)
        {
            buf[i / 8] |= mask;
        }
    }
    return 0;
}

int model_discrete(model_t *m, uint8_t *buf, uint16_t address, uint16_t n)
{
    int rc = log_call(m, M_CALL_DISCRETE, address, n, 0, 0);
    if (rc != 0)
    {
        return rc;
    }
    if (!in_range(address, n, M_DISCRETE_N))
    {
        return 1;
    }
    memset(buf, 0, (size_t)((n + 7) / 8));
    for (uint16_t i = 0; i < n; i++)
    {
        if (m->discrete[address - 1 + i])
        {
            buf[i / 8] |= (uint8_t)(1u << (i % 8));
        }
    }
    return 0;
}

int model_file(model_t *m, uint8_t *buf, uint16_t file, uint16_t record, uint16_t n, int write)
{
    int rc = log_call(m, M_CALL_FILE, record, n, write, file);
    if (rc != 0)
    {
        return rc;
    }
    if (file >= M_FILES_N || (long)record + n > M_FILE_RECORDS_N)
    {
        return 1;
    }
    for (uint16_t i = 0; i < n; i++)
    {
        uint16_t *r = &m->files[file][record + i];
        if (write)
        {
            *r = (uint16_t)((buf[0] << 8) | buf[1]);
        }
        else
        {
            buf[0] = (uint8_t)(*r >> 8);
            buf[1] = (uint8_t)(*r & 0xFF);
        }
        buf += 2;
    }
    return 0;
}
