/*
 * Project Tsukasa - tsh Built-in Commands Header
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

#ifndef _TSH_BUILTINS_H
#define _TSH_BUILTINS_H

#include "shell.h"
#include "vars.h"

int builtin_lookup(const char *name);
int builtin_is_special(const char *name);
int builtin_run(tsh_state_t *sh, int argc, char **argv,
                int in_fd, int out_fd, int err_fd);
const char * const *builtin_names(void);

#endif /* _TSH_BUILTINS_H */
