/*
 * Project Tsukasa - tsh Interactive Line Editor Header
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

#ifndef _TSH_LINE_EDITOR_H
#define _TSH_LINE_EDITOR_H

#include "shell.h"
#include <stddef.h>

void line_editor_init(void);
int line_editor_readline(const char *prompt, char *buf, size_t max_len);
int line_editor_readline_state(tsh_state_t *sh, const char *prompt, char *buf, size_t max_len);

#endif /* _TSH_LINE_EDITOR_H */
