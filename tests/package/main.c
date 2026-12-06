/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 */
#include <modbusfree.h>

#include <stdio.h>

int main(void)
{
    mb_t mb;
    mb_config_t cfg = {0};
    /* No port: rejected, but the library links and the config is visible. */
    if (mb_init(&mb, &cfg) != MB_EINVAL)
    {
        return 1;
    }
    printf("modbusfree %d.%d.%d, RTU %d, ASCII %d, TCP %d, mb_t %u bytes\n", MB_VERSION_MAJOR,
           MB_VERSION_MINOR, MB_VERSION_PATCH, MB_RTU_ENABLED, MB_ASCII_ENABLED, MB_TCP_ENABLED,
           (unsigned)sizeof(mb_t));
    return 0;
}
