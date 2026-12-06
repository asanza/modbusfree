/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 */
#include "frames.h"

uint16_t ref_crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++)
    {
        crc ^= data[i];
        for (int b = 0; b < 8; b++)
        {
            crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
        }
    }
    return crc;
}

uint8_t ref_lrc(const uint8_t *data, size_t len)
{
    unsigned sum = 0;
    for (size_t i = 0; i < len; i++)
    {
        sum += data[i];
    }
    return (uint8_t)(-(int)(sum & 0xFF));
}

size_t rtu_frame(uint8_t address, const uint8_t *pdu, size_t len, uint8_t *out)
{
    out[0] = address;
    for (size_t i = 0; i < len; i++)
    {
        out[1 + i] = pdu[i];
    }
    uint16_t crc = ref_crc16(out, len + 1);
    out[len + 1] = (uint8_t)(crc & 0xFF);
    out[len + 2] = (uint8_t)(crc >> 8);
    return len + 3;
}

size_t ascii_hex(const uint8_t *data, size_t len, uint8_t *out)
{
    static const char hex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < len; i++)
    {
        out[2 * i] = (uint8_t)hex[data[i] >> 4];
        out[2 * i + 1] = (uint8_t)hex[data[i] & 0x0F];
    }
    return 2 * len;
}

size_t ascii_frame(uint8_t address, const uint8_t *pdu, size_t len, uint8_t *out)
{
    uint8_t raw[300];
    raw[0] = address;
    for (size_t i = 0; i < len; i++)
    {
        raw[1 + i] = pdu[i];
    }
    raw[len + 1] = ref_lrc(raw, len + 1);
    size_t n = 0;
    out[n++] = ':';
    n += ascii_hex(raw, len + 2, &out[n]);
    out[n++] = '\r';
    out[n++] = '\n';
    return n;
}

static int nibble(uint8_t c)
{
    if (c >= '0' && c <= '9')
    {
        return c - '0';
    }
    if (c >= 'A' && c <= 'F')
    {
        return c - 'A' + 10;
    }
    return -1;
}

int ascii_decode(const uint8_t *frame, size_t len, uint8_t *out)
{
    if (len < 5 || frame[0] != ':' || frame[len - 2] != '\r' || frame[len - 1] != '\n')
    {
        return -1;
    }
    size_t hexlen = len - 3;
    if (hexlen % 2 != 0)
    {
        return -1;
    }
    for (size_t i = 0; i < hexlen / 2; i++)
    {
        int hi = nibble(frame[1 + 2 * i]);
        int lo = nibble(frame[2 + 2 * i]);
        if (hi < 0 || lo < 0)
        {
            return -1;
        }
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return (int)(hexlen / 2);
}

size_t tcp_adu(uint16_t tid, uint8_t unit, const uint8_t *pdu, size_t len, uint8_t *out)
{
    out[0] = (uint8_t)(tid >> 8);
    out[1] = (uint8_t)(tid & 0xFF);
    out[2] = 0;
    out[3] = 0;
    out[4] = (uint8_t)((len + 1) >> 8);
    out[5] = (uint8_t)((len + 1) & 0xFF);
    out[6] = unit;
    for (size_t i = 0; i < len; i++)
    {
        out[7 + i] = pdu[i];
    }
    return len + 7;
}
