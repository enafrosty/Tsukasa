/*
 * Project Tsukasa - tsh Word, Parameter, Arithmetic, and Glob Expansion Header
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

#ifndef _TSH_EXPAND_H
#define _TSH_EXPAND_H

#include "shell.h"
#include "util.h"

int expand_word_to_fields(tsh_state_t *sh, const char *raw, tsh_strvec_t *out, int *cmdsub_ran);
int expand_word_nosplit(tsh_state_t *sh, const char *raw, char **out, int *cmdsub_ran);
int expand_heredoc_body(tsh_state_t *sh, const char *raw, char **out);
int expand_pattern_word(tsh_state_t *sh, const char *raw, char **pat_out, uint8_t **qmask_out);
int expand_arith_eval(tsh_state_t *sh, const char *expr, long long *out_val);

#endif /* _TSH_EXPAND_H */
