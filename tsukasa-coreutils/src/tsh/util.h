/*
 * Project Tsukasa - tsh String Buffer and Pattern Matching Utilities Header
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

#ifndef _TSH_UTIL_H
#define _TSH_UTIL_H

#include <stddef.h>
#include <stdint.h>

typedef struct tsh_sbuf {
    char *data;
    size_t len;
    size_t cap;
} tsh_sbuf_t;

typedef struct tsh_strvec {
    char **items;
    int count;
    int cap;
} tsh_strvec_t;

void tsh_sbuf_init(tsh_sbuf_t *sb);
int tsh_sbuf_push_char(tsh_sbuf_t *sb, char c);
int tsh_sbuf_push_mem(tsh_sbuf_t *sb, const char *s, size_t n);
int tsh_sbuf_push_str(tsh_sbuf_t *sb, const char *s);
char *tsh_sbuf_take(tsh_sbuf_t *sb);
void tsh_sbuf_free(tsh_sbuf_t *sb);

void tsh_strvec_init(tsh_strvec_t *v);
int tsh_strvec_push(tsh_strvec_t *v, const char *s);
int tsh_strvec_push_take(tsh_strvec_t *v, char *s);
void tsh_strvec_free(tsh_strvec_t *v);

char *tsh_strdup(const char *s);
char *tsh_strndup(const char *s, size_t n);
int tsh_is_valid_name(const char *s);
int tsh_fnmatch(const char *pat, const uint8_t *qmask, const char *str);

#endif /* _TSH_UTIL_H */
