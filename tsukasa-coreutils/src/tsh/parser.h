/*
 * Project Tsukasa - tsh Command Line Parser Header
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

#ifndef _TSH_PARSER_H
#define _TSH_PARSER_H

#include "shell.h"

/*
 * Parse a complete or partial shell program string into an AST.
 * Returns:
 *   0  on success (*out may be NULL if input had only whitespace/comments)
 *   1  if input is incomplete and needs continuation lines
 *  -1  on syntax error
 */
int parser_parse_program(const char *src, tsh_node_t **out, int *incomplete);

tsh_node_t *parser_node_ref(tsh_node_t *node);
void parser_node_unref(tsh_node_t *node);

#endif /* _TSH_PARSER_H */
