/*
 * Project Tsukasa - tsh Execution Engine Header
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

#ifndef _TSH_EXEC_H
#define _TSH_EXEC_H

#include "shell.h"

extern int g_last_exit_status;
extern int g_exit_requested;

char *exec_resolve_path(tsh_state_t *sh, const char *cmd);
int exec_node(tsh_state_t *sh, tsh_node_t *node);
int exec_string_state(tsh_state_t *sh, const char *src);
int exec_script_file(tsh_state_t *sh, const char *path, int missing_ok);
int exec_command_subst(tsh_state_t *sh, const char *cmd, char **out_buf, int *out_status);
void exec_run_exit_trap(tsh_state_t *sh);

int exec_string(const char *line);
int exec_script(const char *path);

#endif /* _TSH_EXEC_H */
