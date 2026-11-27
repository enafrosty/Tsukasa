/*
 * Project Tsukasa - tsh String Buffer and Pattern Matching Utilities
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

#include "util.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

void tsh_sbuf_init(tsh_sbuf_t *sb)
{
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

static int sbuf_reserve(tsh_sbuf_t *sb, size_t extra)
{
    size_t need = sb->len + extra + 1;
    if (need <= sb->cap)
        return 0;
    size_t new_cap = sb->cap ? sb->cap * 2 : 64;
    while (new_cap < need)
        new_cap *= 2;
    char *nb = (char *)realloc(sb->data, new_cap);
    if (!nb)
        return -1;
    sb->data = nb;
    sb->cap = new_cap;
    return 0;
}

int tsh_sbuf_push_char(tsh_sbuf_t *sb, char c)
{
    if (sbuf_reserve(sb, 1) != 0)
        return -1;
    sb->data[sb->len++] = c;
    sb->data[sb->len] = '\0';
    return 0;
}

int tsh_sbuf_push_mem(tsh_sbuf_t *sb, const char *s, size_t n)
{
    if (n == 0)
        return sbuf_reserve(sb, 0);
    if (sbuf_reserve(sb, n) != 0)
        return -1;
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
    return 0;
}

int tsh_sbuf_push_str(tsh_sbuf_t *sb, const char *s)
{
    if (!s)
        return sbuf_reserve(sb, 0);
    return tsh_sbuf_push_mem(sb, s, strlen(s));
}

char *tsh_sbuf_take(tsh_sbuf_t *sb)
{
    if (!sb->data)
        return tsh_strdup("");
    char *res = sb->data;
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
    return res;
}

void tsh_sbuf_free(tsh_sbuf_t *sb)
{
    if (sb->data)
        free(sb->data);
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

void tsh_strvec_init(tsh_strvec_t *v)
{
    v->items = NULL;
    v->count = 0;
    v->cap = 0;
}

int tsh_strvec_push_take(tsh_strvec_t *v, char *s)
{
    if (!s)
        return -1;
    if (v->count + 2 > v->cap) {
        int ncap = v->cap ? v->cap * 2 : 16;
        char **ni = (char **)realloc(v->items, (size_t)ncap * sizeof(char *));
        if (!ni) {
            free(s);
            return -1;
        }
        v->items = ni;
        v->cap = ncap;
    }
    v->items[v->count++] = s;
    v->items[v->count] = NULL;
    return 0;
}

int tsh_strvec_push(tsh_strvec_t *v, const char *s)
{
    char *dup = tsh_strdup(s ? s : "");
    if (!dup)
        return -1;
    return tsh_strvec_push_take(v, dup);
}

void tsh_strvec_free(tsh_strvec_t *v)
{
    if (v->items) {
        for (int i = 0; i < v->count; i++)
            free(v->items[i]);
        free(v->items);
    }
    v->items = NULL;
    v->count = 0;
    v->cap = 0;
}

char *tsh_strdup(const char *s)
{
    if (!s)
        return NULL;
    size_t len = strlen(s);
    char *p = (char *)malloc(len + 1);
    if (!p)
        return NULL;
    memcpy(p, s, len + 1);
    return p;
}

char *tsh_strndup(const char *s, size_t n)
{
    if (!s)
        return NULL;
    size_t len = 0;
    while (len < n && s[len])
        len++;
    char *p = (char *)malloc(len + 1);
    if (!p)
        return NULL;
    memcpy(p, s, len);
    p[len] = '\0';
    return p;
}

int tsh_is_valid_name(const char *s)
{
    if (!s || (!isalpha((unsigned char)s[0]) && s[0] != '_'))
        return 0;
    for (size_t i = 1; s[i]; i++) {
        if (!isalnum((unsigned char)s[i]) && s[i] != '_')
            return 0;
    }
    return 1;
}

static int match_bracket(const char *pat, const uint8_t *qmask, size_t pi,
                         char ch, size_t *next_pi)
{
    size_t j = pi + 1;
    int negate = 0;
    if (pat[j] == '!' || pat[j] == '^') {
        negate = 1;
        j++;
    }

    int matched = 0;
    int first = 1;
    while (pat[j]) {
        if (pat[j] == ']' && !first && (!qmask || !qmask[j])) {
            *next_pi = j + 1;
            return negate ? !matched : matched;
        }
        first = 0;
        unsigned char c1 = (unsigned char)pat[j];
        if (pat[j + 1] == '-' && pat[j + 2] &&
            !(pat[j + 2] == ']' && (!qmask || !qmask[j + 2]))) {
            unsigned char c2 = (unsigned char)pat[j + 2];
            unsigned char uc = (unsigned char)ch;
            if (c1 <= uc && uc <= c2)
                matched = 1;
            j += 3;
        } else {
            if ((unsigned char)ch == c1)
                matched = 1;
            j++;
        }
    }

    /* Unclosed '[' falls back to literal '[' comparison. */
    *next_pi = pi + 1;
    return ch == '[';
}

static int fnmatch_rec(const char *pat, const uint8_t *qmask, size_t pi,
                       const char *str, size_t si)
{
    while (pat[pi]) {
        int quoted = (qmask != NULL && qmask[pi] != 0);
        char pc = pat[pi];

        if (!quoted && pc == '*') {
            while (pat[pi] == '*' && (!qmask || !qmask[pi]))
                pi++;
            if (!pat[pi])
                return 1;
            for (size_t k = si; ; k++) {
                if (fnmatch_rec(pat, qmask, pi, str, k))
                    return 1;
                if (!str[k])
                    return 0;
            }
        }

        if (!str[si])
            return 0;

        if (!quoted && pc == '?') {
            pi++;
            si++;
            continue;
        }

        if (!quoted && pc == '[') {
            size_t next_pi = pi + 1;
            if (!match_bracket(pat, qmask, pi, str[si], &next_pi))
                return 0;
            pi = next_pi;
            si++;
            continue;
        }

        if (pc != str[si])
            return 0;
        pi++;
        si++;
    }

    return str[si] == '\0';
}

int tsh_fnmatch(const char *pat, const uint8_t *qmask, const char *str)
{
    if (!pat || !str)
        return 0;
    return fnmatch_rec(pat, qmask, 0, str, 0);
}
