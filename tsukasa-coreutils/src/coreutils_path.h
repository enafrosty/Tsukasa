/*
 * Project Tsukasa — Coreutils Path Helpers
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

#ifndef TSUKASA_COREUTILS_PATH_H
#define TSUKASA_COREUTILS_PATH_H

#include <stddef.h>

int coreutils_make_child_path(char *out, size_t cap, const char *parent, const char *name);
int coreutils_copy_path(const char *tool, const char *src, const char *dst, int recursive, int moving);
int coreutils_remove_path(const char *tool, const char *path, int recursive, int force);

#endif
