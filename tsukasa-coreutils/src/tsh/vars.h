/*
 * Project Tsukasa - tsh Shell Variable, Scope, Alias, and Trap Store Header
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

#ifndef _TSH_VARS_H
#define _TSH_VARS_H

#include "shell.h"

void vars_init(tsh_state_t *sh, char **initial_envp, const char *arg0);
void vars_cleanup(tsh_state_t *sh);

const char *var_get(tsh_state_t *sh, const char *name);
int var_is_set(tsh_state_t *sh, const char *name);
int var_set(tsh_state_t *sh, const char *name, const char *value, int export_flag);
int var_export(tsh_state_t *sh, const char *name);
int var_unset(tsh_state_t *sh, const char *name);

int var_push_scope(tsh_state_t *sh, char **new_pos, int new_pos_count);
void var_pop_scope(tsh_state_t *sh);
int var_make_local(tsh_state_t *sh, const char *name, const char *value, int has_value);

void var_set_positional(tsh_state_t *sh, char **params, int count);
int var_shift_positional(tsh_state_t *sh, int n);

char **vars_build_envp(tsh_state_t *sh);

void func_set(tsh_state_t *sh, const char *name, tsh_node_t *body);
tsh_node_t *func_get(tsh_state_t *sh, const char *name);
int func_unset(tsh_state_t *sh, const char *name);

void alias_set(tsh_state_t *sh, const char *name, const char *value);
const char *alias_get(tsh_state_t *sh, const char *name);
int alias_unset(tsh_state_t *sh, const char *name);

int trap_parse_signal(const char *spec);
const char *trap_signal_name(int sig);
int trap_set(tsh_state_t *sh, int sig, const char *action);

/* Legacy compatibility helpers used across tsh modules */
void env_init(char **initial_envp);
const char *env_get(const char *name);
int env_set(const char *name, const char *value);
char **env_get_all(void);
void env_cleanup(void);

#endif /* _TSH_VARS_H */
