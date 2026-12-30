/*
 * Project Tsukasa - Dynamically Linked PIE Smoke Test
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
#include "foo.h"

static int g_pie_init = 0;

__attribute__((constructor))
static void pie_init(void)
{
    g_pie_init = 1;
}

int main(void)
{
    int sum = foo_add(20, 22);
    return (sum == 42 && g_pie_init == 1 && foo_ctor_ready() == 1) ? 0 : 1;
}
