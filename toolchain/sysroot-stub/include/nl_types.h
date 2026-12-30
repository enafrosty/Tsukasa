/*
 * Project Tsukasa - Message Catalogs Header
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

#ifndef _TSUKASA_NL_TYPES_H
#define _TSUKASA_NL_TYPES_H
#define NL_CAT_LOCALE 1

typedef void *nl_catd;
typedef int nl_item;

#ifdef __cplusplus
extern "C" {
#endif

nl_catd catopen(const char *name, int flag);
char *catgets(nl_catd catalog, int set_number, int message_number, const char *message);
int catclose(nl_catd catalog);

#ifdef __cplusplus
}
#endif

#endif
