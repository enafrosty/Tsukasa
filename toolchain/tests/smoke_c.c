/*
 * Project Tsukasa - Hosted C17 Toolchain Smoke Test
 *
 * Copyright (C) 2025-2026 frosty (@enafrosty) and Project Tsukasa contributors.
 *
 * Project Tsukasa was created and is maintained by frosty (@enafrosty).
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. See the top-level LICENSE file.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#ifndef __TSUKASA__
#error "__TSUKASA__ must be predefined"
#endif

#ifndef __unix__
#error "__unix__ must be predefined"
#endif

#ifdef __linux__
#error "__linux__ must not be predefined"
#endif

static int g_init_ran = 0;

__attribute__((constructor))
static void on_init(void)
{
    g_init_ran = 1;
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char *buf = (char *)malloc(32);
    if (!buf)
        return 1;
    strcpy(buf, "tsukasa");
    int rc = (strcmp(buf, "tsukasa") == 0 && g_init_ran == 1) ? 0 : 2;
    free(buf);
    return rc;
}
