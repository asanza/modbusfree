/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Built against reduced configurations (see CMakeLists.txt): checks that
 * every combination compiles cleanly, links, and that each enabled mode can
 * be initialised, polled and closed.
 */
#include "modbusfree.h"

#include <stdio.h>

#if MB_RTU_ENABLED || MB_ASCII_ENABLED
static bool ok_init(void *ctx, uint32_t baud, uint8_t bits, mb_parity_t parity, uint8_t stop)
{
    (void)ctx;
    (void)baud;
    (void)bits;
    (void)parity;
    (void)stop;
    return true;
}
static void enable(void *ctx, bool rx, bool tx)
{
    (void)ctx;
    (void)rx;
    (void)tx;
}
#if MB_SER_BUFFERED_IO
static bool send(void *ctx, const uint8_t *data, uint16_t len)
{
    (void)ctx;
    (void)data;
    (void)len;
    return true;
}
#else
static bool get_byte(void *ctx, uint8_t *b)
{
    (void)ctx;
    *b = 0;
    return true;
}
static bool put_byte(void *ctx, uint8_t b)
{
    (void)ctx;
    (void)b;
    return true;
}
#endif
static bool timer_init(void *ctx, uint16_t t)
{
    (void)ctx;
    (void)t;
    return true;
}
static void timer_noop(void *ctx)
{
    (void)ctx;
}
#endif

#if MB_TCP_ENABLED
static bool tcp_init(void *ctx, uint16_t port)
{
    (void)ctx;
    (void)port;
    return true;
}
static bool tcp_send(void *ctx, const uint8_t *adu, uint16_t len)
{
    (void)ctx;
    (void)adu;
    (void)len;
    return true;
}
#endif

static void critical_noop(void *ctx)
{
    (void)ctx;
}

static const mb_port_ops_t ops = {
#if MB_RTU_ENABLED || MB_ASCII_ENABLED
    .serial_init = ok_init,
    .serial_enable = enable,
#if MB_SER_BUFFERED_IO
    .serial_send = send,
#else
    .serial_get_byte = get_byte,
    .serial_put_byte = put_byte,
#endif
    .timer_init = timer_init,
    .timer_enable = timer_noop,
    .timer_disable = timer_noop,
#endif
#if MB_TCP_ENABLED
    .tcp_init = tcp_init,
    .tcp_send = tcp_send,
#endif
    .enter_critical = critical_noop,
    .exit_critical = critical_noop,
};

/* The port table only holds the functions of the enabled transports and
 * serial I/O mode. */
#define SERIAL_OPS (MB_SER_BUFFERED_IO ? 9 : 10)
#define TCP_OPS 4
#define COMMON_OPS 4
typedef char ops_table_has_only_enabled_transports
    [sizeof(mb_port_ops_t) ==
             sizeof(void (*)(void)) *
                 (COMMON_OPS + ((MB_RTU_ENABLED || MB_ASCII_ENABLED) ? SERIAL_OPS : 0) +
                  (MB_TCP_ENABLED ? TCP_OPS : 0))
         ? 1
         : -1];

static int check_mode(mb_mode_t mode)
{
    mb_t mb;
    mb_config_t cfg = {
        .mode = mode,
        .port = &ops,
        .slave_address = 1,
        .baud_rate = 9600,
    };
    if (mb_init(&mb, &cfg) != MB_OK || mb_enable(&mb) != MB_OK)
    {
        return 1;
    }
    for (int i = 0; i < 3; i++)
    {
#if MB_RTU_ENABLED || MB_ASCII_ENABLED
#if MB_SER_BUFFERED_IO
        static const uint8_t rx[] = {1, 0x11};
        (void)mb_port_on_rx_bytes(&mb, rx, sizeof(rx));
        (void)mb_port_on_rx_frame(&mb, rx, sizeof(rx));
        (void)mb_port_on_tx_done(&mb);
#else
        (void)mb_port_on_rx(&mb);
        (void)mb_port_on_tx_empty(&mb);
#endif
        (void)mb_port_on_timer(&mb);
#endif
#if MB_TCP_ENABLED
        if (mode == MB_MODE_TCP)
        {
            static const uint8_t adu[] = {0, 1, 0, 0, 0, 2, 1, 0x11};
            uint16_t taken = 0;
            (void)mb_port_on_tcp_data(&mb, adu, sizeof(adu), &taken);
            mb_port_on_tcp_reset(&mb);
        }
#endif
        (void)mb_poll(&mb);
    }
    mb_stats_t stats;
    mb_get_stats(&mb, &stats);
    mb_clear_stats(&mb);
    (void)mb_set_slave_id(&mb, 1, true, NULL, 0);
    if (mb_disable(&mb) != MB_OK || mb_close(&mb) != MB_OK)
    {
        return 1;
    }
    return 0;
}

int main(void)
{
    int failures = 0;
    uint8_t bits[2] = {0, 0};
    mb_util_set_bits(bits, 3, 4, 0xF);
    failures += mb_util_get_bits(bits, 3, 4) == 0xF ? 0 : 1;
#if MB_RTU_ENABLED
    failures += check_mode(MB_MODE_RTU);
#endif
#if MB_ASCII_ENABLED
    failures += check_mode(MB_MODE_ASCII);
#endif
#if MB_TCP_ENABLED
    failures += check_mode(MB_MODE_TCP);
#endif
    printf("%s\n", failures == 0 ? "OK" : "FAIL");
    return failures;
}
