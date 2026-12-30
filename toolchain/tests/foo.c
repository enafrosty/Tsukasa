/*
 * Project Tsukasa - Shared Library Smoke Test Implementation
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

#include "foo.h"

static int g_foo_ready = 0;

__attribute__((constructor))
static void foo_init(void)
{
    g_foo_ready = 1;
}

int foo_add(int a, int b)
{
    return a + b;
}

int foo_ctor_ready(void)
{
    return g_foo_ready;
}
