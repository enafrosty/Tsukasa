/*
 * Project Tsukasa - tsh Word, Parameter, Arithmetic, and Glob Expansion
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

#include "expand.h"
#include "vars.h"
#include "exec.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>

typedef struct exp_buf {
    char *text;
    uint8_t *qmask;
    size_t len;
    size_t cap;
    int had_quotes;
    int had_at_empty;
    int cmdsub_ran;
} exp_buf_t;

static void exp_buf_init(exp_buf_t *eb)
{
    memset(eb, 0, sizeof(*eb));
}

static void exp_buf_free(exp_buf_t *eb)
{
    free(eb->text);
    free(eb->qmask);
    memset(eb, 0, sizeof(*eb));
}

static int exp_buf_push(exp_buf_t *eb, char c, uint8_t q)
{
    if (eb->len + 2 > eb->cap) {
        size_t ncap = eb->cap ? eb->cap * 2 : 64;
        char *nt = (char *)realloc(eb->text, ncap);
        uint8_t *nq = (uint8_t *)realloc(eb->qmask, ncap);
        if (!nt || !nq) {
            if (nt) eb->text = nt;
            if (nq) eb->qmask = nq;
            return -1;
        }
        eb->text = nt;
        eb->qmask = nq;
        eb->cap = ncap;
    }
    eb->text[eb->len] = c;
    eb->qmask[eb->len] = q;
    eb->len++;
    eb->text[eb->len] = '\0';
    eb->qmask[eb->len] = 0;
    return 0;
}

static int exp_buf_push_str(exp_buf_t *eb, const char *s, uint8_t q)
{
    if (!s)
        return 0;
    for (size_t i = 0; s[i]; i++) {
        if (exp_buf_push(eb, s[i], q) != 0)
            return -1;
    }
    return 0;
}

/* Forward declaration for recursive arithmetic/parameter expansion */
static int expand_fragment(tsh_state_t *sh, const char *raw, size_t len,
                           int in_dquote, int heredoc_mode, exp_buf_t *eb);

/* ---- Arithmetic Expression Evaluator ---- */

typedef struct arith_parser {
    tsh_state_t *sh;
    const char *s;
    size_t pos;
    int err;
} arith_parser_t;

static void arith_skip_ws(arith_parser_t *ap)
{
    while (ap->s[ap->pos] && isspace((unsigned char)ap->s[ap->pos]))
        ap->pos++;
}

static long long arith_expr(arith_parser_t *ap);

static long long arith_read_var(tsh_state_t *sh, const char *name, int *err)
{
    const char *v = var_get(sh, name);
    if (!v) {
        if (sh->flag_nounset) {
            dprintf(STDERR_FILENO, "tsh: %s: unbound variable\n", name);
            *err = 1;
        }
        return 0;
    }
    if (!v[0])
        return 0;
    char *endp = NULL;
    long long num = strtoll(v, &endp, 0);
    if (endp && *endp == '\0')
        return num;
    long long nested = 0;
    if (expand_arith_eval(sh, v, &nested) != 0) {
        *err = 1;
        return 0;
    }
    return nested;
}

static void arith_write_var(tsh_state_t *sh, const char *name, long long val)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "%lld", val);
    var_set(sh, name, buf, 0);
}

static int arith_parse_ident(arith_parser_t *ap, char *out, size_t cap)
{
    size_t start = ap->pos;
    if (!isalpha((unsigned char)ap->s[start]) && ap->s[start] != '_')
        return 0;
    size_t i = start + 1;
    while (isalnum((unsigned char)ap->s[i]) || ap->s[i] == '_')
        i++;
    size_t n = i - start;
    if (n >= cap)
        n = cap - 1;
    memcpy(out, ap->s + start, n);
    out[n] = '\0';
    ap->pos = i;
    return 1;
}

static long long arith_primary(arith_parser_t *ap)
{
    arith_skip_ws(ap);
    if (ap->err)
        return 0;

    char c = ap->s[ap->pos];
    if (c == '(') {
        ap->pos++;
        long long v = arith_expr(ap);
        arith_skip_ws(ap);
        if (ap->s[ap->pos] == ')')
            ap->pos++;
        else
            ap->err = 1;
        return v;
    }

    if (isdigit((unsigned char)c)) {
        char *endp = NULL;
        long long v = strtoll(ap->s + ap->pos, &endp, 0);
        if (endp == ap->s + ap->pos) {
            ap->err = 1;
            return 0;
        }
        ap->pos = (size_t)(endp - ap->s);
        return v;
    }

    if (isalpha((unsigned char)c) || c == '_') {
        char name[128];
        arith_parse_ident(ap, name, sizeof(name));
        arith_skip_ws(ap);
        if (ap->s[ap->pos] == '+' && ap->s[ap->pos + 1] == '+') {
            ap->pos += 2;
            long long oldv = arith_read_var(ap->sh, name, &ap->err);
            if (!ap->err)
                arith_write_var(ap->sh, name, oldv + 1);
            return oldv;
        }
        if (ap->s[ap->pos] == '-' && ap->s[ap->pos + 1] == '-') {
            ap->pos += 2;
            long long oldv = arith_read_var(ap->sh, name, &ap->err);
            if (!ap->err)
                arith_write_var(ap->sh, name, oldv - 1);
            return oldv;
        }
        return arith_read_var(ap->sh, name, &ap->err);
    }

    ap->err = 1;
    return 0;
}

static long long arith_unary(arith_parser_t *ap)
{
    arith_skip_ws(ap);
    if (ap->err)
        return 0;

    if (ap->s[ap->pos] == '+' && ap->s[ap->pos + 1] == '+') {
        ap->pos += 2;
        arith_skip_ws(ap);
        char name[128];
        if (!arith_parse_ident(ap, name, sizeof(name))) {
            ap->err = 1;
            return 0;
        }
        long long nv = arith_read_var(ap->sh, name, &ap->err) + 1;
        if (!ap->err)
            arith_write_var(ap->sh, name, nv);
        return nv;
    }
    if (ap->s[ap->pos] == '-' && ap->s[ap->pos + 1] == '-') {
        ap->pos += 2;
        arith_skip_ws(ap);
        char name[128];
        if (!arith_parse_ident(ap, name, sizeof(name))) {
            ap->err = 1;
            return 0;
        }
        long long nv = arith_read_var(ap->sh, name, &ap->err) - 1;
        if (!ap->err)
            arith_write_var(ap->sh, name, nv);
        return nv;
    }
    if (ap->s[ap->pos] == '+') {
        ap->pos++;
        return arith_unary(ap);
    }
    if (ap->s[ap->pos] == '-') {
        ap->pos++;
        return -arith_unary(ap);
    }
    if (ap->s[ap->pos] == '!') {
        ap->pos++;
        return !arith_unary(ap);
    }
    if (ap->s[ap->pos] == '~') {
        ap->pos++;
        return ~arith_unary(ap);
    }

    return arith_primary(ap);
}

static long long arith_mul(arith_parser_t *ap)
{
    long long v = arith_unary(ap);
    for (;;) {
        arith_skip_ws(ap);
        char op = ap->s[ap->pos];
        if (op != '*' && op != '/' && op != '%')
            break;
        if (ap->s[ap->pos + 1] == '=')
            break;
        ap->pos++;
        long long r = arith_unary(ap);
        if (ap->err)
            return 0;
        if ((op == '/' || op == '%') && r == 0) {
            dprintf(STDERR_FILENO, "tsh: division by 0\n");
            ap->err = 1;
            return 0;
        }
        if (op == '*') v *= r;
        else if (op == '/') v /= r;
        else v %= r;
    }
    return v;
}

static long long arith_add(arith_parser_t *ap)
{
    long long v = arith_mul(ap);
    for (;;) {
        arith_skip_ws(ap);
        char op = ap->s[ap->pos];
        if ((op != '+' && op != '-') || ap->s[ap->pos + 1] == '=')
            break;
        ap->pos++;
        long long r = arith_mul(ap);
        v = (op == '+') ? (v + r) : (v - r);
    }
    return v;
}

static long long arith_shift(arith_parser_t *ap)
{
    long long v = arith_add(ap);
    for (;;) {
        arith_skip_ws(ap);
        if (ap->s[ap->pos] == '<' && ap->s[ap->pos + 1] == '<' && ap->s[ap->pos + 2] != '=') {
            ap->pos += 2;
            long long r = arith_add(ap);
            v = v << (r & 63);
        } else if (ap->s[ap->pos] == '>' && ap->s[ap->pos + 1] == '>' && ap->s[ap->pos + 2] != '=') {
            ap->pos += 2;
            long long r = arith_add(ap);
            v = v >> (r & 63);
        } else {
            break;
        }
    }
    return v;
}

static long long arith_rel(arith_parser_t *ap)
{
    long long v = arith_shift(ap);
    for (;;) {
        arith_skip_ws(ap);
        if (ap->s[ap->pos] == '<' && ap->s[ap->pos + 1] == '=') {
            ap->pos += 2;
            v = (v <= arith_shift(ap)) ? 1 : 0;
        } else if (ap->s[ap->pos] == '>' && ap->s[ap->pos + 1] == '=') {
            ap->pos += 2;
            v = (v >= arith_shift(ap)) ? 1 : 0;
        } else if (ap->s[ap->pos] == '<' && ap->s[ap->pos + 1] != '<') {
            ap->pos++;
            v = (v < arith_shift(ap)) ? 1 : 0;
        } else if (ap->s[ap->pos] == '>' && ap->s[ap->pos + 1] != '>') {
            ap->pos++;
            v = (v > arith_shift(ap)) ? 1 : 0;
        } else {
            break;
        }
    }
    return v;
}

static long long arith_eq(arith_parser_t *ap)
{
    long long v = arith_rel(ap);
    for (;;) {
        arith_skip_ws(ap);
        if (ap->s[ap->pos] == '=' && ap->s[ap->pos + 1] == '=') {
            ap->pos += 2;
            v = (v == arith_rel(ap)) ? 1 : 0;
        } else if (ap->s[ap->pos] == '!' && ap->s[ap->pos + 1] == '=') {
            ap->pos += 2;
            v = (v != arith_rel(ap)) ? 1 : 0;
        } else {
            break;
        }
    }
    return v;
}

static long long arith_bitand(arith_parser_t *ap)
{
    long long v = arith_eq(ap);
    for (;;) {
        arith_skip_ws(ap);
        if (ap->s[ap->pos] == '&' && ap->s[ap->pos + 1] != '&' && ap->s[ap->pos + 1] != '=') {
            ap->pos++;
            v &= arith_eq(ap);
        } else {
            break;
        }
    }
    return v;
}

static long long arith_bitxor(arith_parser_t *ap)
{
    long long v = arith_bitand(ap);
    for (;;) {
        arith_skip_ws(ap);
        if (ap->s[ap->pos] == '^' && ap->s[ap->pos + 1] != '=') {
            ap->pos++;
            v ^= arith_bitand(ap);
        } else {
            break;
        }
    }
    return v;
}

static long long arith_bitor(arith_parser_t *ap)
{
    long long v = arith_bitxor(ap);
    for (;;) {
        arith_skip_ws(ap);
        if (ap->s[ap->pos] == '|' && ap->s[ap->pos + 1] != '|' && ap->s[ap->pos + 1] != '=') {
            ap->pos++;
            v |= arith_bitxor(ap);
        } else {
            break;
        }
    }
    return v;
}

static long long arith_land(arith_parser_t *ap)
{
    long long v = arith_bitor(ap);
    for (;;) {
        arith_skip_ws(ap);
        if (ap->s[ap->pos] == '&' && ap->s[ap->pos + 1] == '&') {
            ap->pos += 2;
            if (!v) {
                arith_parser_t dry = *ap;
                (void)arith_bitor(&dry);
                ap->pos = dry.pos;
                ap->err |= dry.err;
                v = 0;
            } else {
                v = arith_bitor(ap) ? 1 : 0;
            }
        } else {
            break;
        }
    }
    return v;
}

static long long arith_lor(arith_parser_t *ap)
{
    long long v = arith_land(ap);
    for (;;) {
        arith_skip_ws(ap);
        if (ap->s[ap->pos] == '|' && ap->s[ap->pos + 1] == '|') {
            ap->pos += 2;
            if (v) {
                arith_parser_t dry = *ap;
                (void)arith_land(&dry);
                ap->pos = dry.pos;
                ap->err |= dry.err;
                v = 1;
            } else {
                v = arith_land(ap) ? 1 : 0;
            }
        } else {
            break;
        }
    }
    return v;
}

static long long arith_assign(arith_parser_t *ap);

static long long arith_cond(arith_parser_t *ap)
{
    long long c = arith_lor(ap);
    arith_skip_ws(ap);
    if (ap->s[ap->pos] == '?') {
        ap->pos++;
        long long tval = arith_expr(ap);
        arith_skip_ws(ap);
        if (ap->s[ap->pos] != ':') {
            ap->err = 1;
            return 0;
        }
        ap->pos++;
        long long fval = arith_cond(ap);
        return c ? tval : fval;
    }
    return c;
}

static long long arith_assign(arith_parser_t *ap)
{
    arith_skip_ws(ap);
    size_t save = ap->pos;
    char name[128];
    if (arith_parse_ident(ap, name, sizeof(name))) {
        arith_skip_ws(ap);
        const char *op = ap->s + ap->pos;
        int op_len = 0;
        int kind = 0;
        if (op[0] == '=' && op[1] != '=') { op_len = 1; kind = 1; }
        else if (op[0] == '+' && op[1] == '=') { op_len = 2; kind = 2; }
        else if (op[0] == '-' && op[1] == '=') { op_len = 2; kind = 3; }
        else if (op[0] == '*' && op[1] == '=') { op_len = 2; kind = 4; }
        else if (op[0] == '/' && op[1] == '=') { op_len = 2; kind = 5; }
        else if (op[0] == '%' && op[1] == '=') { op_len = 2; kind = 6; }
        else if (op[0] == '<' && op[1] == '<' && op[2] == '=') { op_len = 3; kind = 7; }
        else if (op[0] == '>' && op[1] == '>' && op[2] == '=') { op_len = 3; kind = 8; }
        else if (op[0] == '&' && op[1] == '=') { op_len = 2; kind = 9; }
        else if (op[0] == '^' && op[1] == '=') { op_len = 2; kind = 10; }
        else if (op[0] == '|' && op[1] == '=') { op_len = 2; kind = 11; }

        if (kind > 0) {
            ap->pos += (size_t)op_len;
            long long rhs = arith_assign(ap);
            if (ap->err)
                return 0;
            long long lhs = (kind == 1) ? 0 : arith_read_var(ap->sh, name, &ap->err);
            if (ap->err)
                return 0;
            long long res = rhs;
            switch (kind) {
            case 1: res = rhs; break;
            case 2: res = lhs + rhs; break;
            case 3: res = lhs - rhs; break;
            case 4: res = lhs * rhs; break;
            case 5:
                if (rhs == 0) { dprintf(STDERR_FILENO, "tsh: division by 0\n"); ap->err = 1; return 0; }
                res = lhs / rhs;
                break;
            case 6:
                if (rhs == 0) { dprintf(STDERR_FILENO, "tsh: division by 0\n"); ap->err = 1; return 0; }
                res = lhs % rhs;
                break;
            case 7: res = lhs << (rhs & 63); break;
            case 8: res = lhs >> (rhs & 63); break;
            case 9: res = lhs & rhs; break;
            case 10: res = lhs ^ rhs; break;
            case 11: res = lhs | rhs; break;
            default: break;
            }
            arith_write_var(ap->sh, name, res);
            return res;
        }
    }

    ap->pos = save;
    return arith_cond(ap);
}

static long long arith_expr(arith_parser_t *ap)
{
    long long v = arith_assign(ap);
    for (;;) {
        arith_skip_ws(ap);
        if (ap->s[ap->pos] != ',')
            break;
        ap->pos++;
        v = arith_assign(ap);
    }
    return v;
}

int expand_arith_eval(tsh_state_t *sh, const char *expr, long long *out_val)
{
    exp_buf_t eb;
    exp_buf_init(&eb);
    if (expand_fragment(sh, expr, strlen(expr), 1, 1, &eb) != 0) {
        exp_buf_free(&eb);
        return -1;
    }

    const char *expanded = eb.text ? eb.text : "";
    arith_parser_t ap;
    ap.sh = sh;
    ap.s = expanded;
    ap.pos = 0;
    ap.err = 0;

    arith_skip_ws(&ap);
    if (ap.s[ap.pos] == '\0') {
        exp_buf_free(&eb);
        *out_val = 0;
        return 0;
    }

    long long res = arith_expr(&ap);
    arith_skip_ws(&ap);
    if (ap.err || ap.s[ap.pos] != '\0') {
        if (!ap.err)
            dprintf(STDERR_FILENO, "tsh: arithmetic syntax error: %s\n", expanded);
        exp_buf_free(&eb);
        return -1;
    }

    exp_buf_free(&eb);
    *out_val = res;
    return 0;
}

/* ---- Parameter & Command Substitution Helpers ---- */

static int lookup_special_or_var(tsh_state_t *sh, const char *name,
                                 const char **val_out, char *tmp_buf, size_t tmp_cap)
{
    if (strcmp(name, "?") == 0) {
        snprintf(tmp_buf, tmp_cap, "%d", sh->last_status);
        *val_out = tmp_buf;
        return 1;
    }
    if (strcmp(name, "$") == 0) {
        snprintf(tmp_buf, tmp_cap, "%ld", (long)sh->shell_pid);
        *val_out = tmp_buf;
        return 1;
    }
    if (strcmp(name, "!") == 0) {
        if (sh->last_bg_pid > 0) {
            snprintf(tmp_buf, tmp_cap, "%ld", (long)sh->last_bg_pid);
            *val_out = tmp_buf;
            return 1;
        }
        *val_out = NULL;
        return 0;
    }
    if (strcmp(name, "#") == 0) {
        snprintf(tmp_buf, tmp_cap, "%d", sh->pos_count);
        *val_out = tmp_buf;
        return 1;
    }
    if (isdigit((unsigned char)name[0])) {
        char *endp = NULL;
        long idx = strtol(name, &endp, 10);
        if (endp && *endp == '\0') {
            if (idx == 0) {
                *val_out = sh->arg0 ? sh->arg0 : "tsh";
                return 1;
            }
            if (idx >= 1 && idx <= sh->pos_count) {
                *val_out = sh->pos_params[idx - 1];
                return 1;
            }
            *val_out = NULL;
            return 0;
        }
    }
    const char *v = var_get(sh, name);
    *val_out = v;
    return (v != NULL);
}

static int append_at_or_star(tsh_state_t *sh, int is_at, int in_dquote, exp_buf_t *eb)
{
    if (is_at && in_dquote) {
        if (sh->pos_count == 0) {
            eb->had_at_empty = 1;
            return 0;
        }
        for (int i = 0; i < sh->pos_count; i++) {
            if (i > 0) {
                if (exp_buf_push(eb, '\x01', 2) != 0)
                    return -1;
            }
            if (exp_buf_push_str(eb, sh->pos_params[i], 1) != 0)
                return -1;
        }
        return 0;
    }

    char sep = ' ';
    if (!is_at && in_dquote) {
        const char *ifs = var_get(sh, "IFS");
        if (ifs)
            sep = ifs[0];
    }

    uint8_t q = in_dquote ? 1 : 0;
    for (int i = 0; i < sh->pos_count; i++) {
        if (i > 0 && sep != '\0') {
            if (exp_buf_push(eb, sep, q) != 0)
                return -1;
        }
        if (exp_buf_push_str(eb, sh->pos_params[i], q) != 0)
            return -1;
    }
    return 0;
}

static int expand_braced_param(tsh_state_t *sh, const char *inner, size_t inner_len,
                               int in_dquote, exp_buf_t *eb)
{
    if (inner_len == 0) {
        dprintf(STDERR_FILENO, "tsh: bad substitution\n");
        return -1;
    }

    uint8_t q = in_dquote ? 1 : 0;
    char tmp[64];

    if (inner[0] == '#' && inner_len > 1) {
        char *name = tsh_strndup(inner + 1, inner_len - 1);
        if (!name)
            return -1;
        if (strcmp(name, "@") == 0 || strcmp(name, "*") == 0) {
            snprintf(tmp, sizeof(tmp), "%d", sh->pos_count);
            free(name);
            return exp_buf_push_str(eb, tmp, q);
        }
        const char *val = NULL;
        int is_set = lookup_special_or_var(sh, name, &val, tmp, sizeof(tmp));
        if (!is_set && sh->flag_nounset) {
            dprintf(STDERR_FILENO, "tsh: %s: unbound variable\n", name);
            free(name);
            return -1;
        }
        size_t slen = val ? strlen(val) : 0;
        free(name);
        snprintf(tmp, sizeof(tmp), "%zu", slen);
        return exp_buf_push_str(eb, tmp, q);
    }

    size_t ni = 0;
    if (inner[0] == '?' || inner[0] == '$' || inner[0] == '!' ||
        inner[0] == '#' || inner[0] == '@' || inner[0] == '*') {
        ni = 1;
    } else if (isdigit((unsigned char)inner[0])) {
        while (ni < inner_len && isdigit((unsigned char)inner[ni]))
            ni++;
    } else if (isalpha((unsigned char)inner[0]) || inner[0] == '_') {
        while (ni < inner_len && (isalnum((unsigned char)inner[ni]) || inner[ni] == '_'))
            ni++;
    } else {
        dprintf(STDERR_FILENO, "tsh: bad substitution\n");
        return -1;
    }

    char *name = tsh_strndup(inner, ni);
    if (!name)
        return -1;

    if (ni == inner_len) {
        if (strcmp(name, "@") == 0 || strcmp(name, "*") == 0) {
            int rc = append_at_or_star(sh, name[0] == '@', in_dquote, eb);
            free(name);
            return rc;
        }
        const char *val = NULL;
        int is_set = lookup_special_or_var(sh, name, &val, tmp, sizeof(tmp));
        if (!is_set && sh->flag_nounset) {
            dprintf(STDERR_FILENO, "tsh: %s: unbound variable\n", name);
            free(name);
            return -1;
        }
        free(name);
        return exp_buf_push_str(eb, val ? val : "", q);
    }

    int colon = 0;
    size_t op_pos = ni;
    if (inner[op_pos] == ':') {
        colon = 1;
        op_pos++;
    }
    if (op_pos >= inner_len) {
        dprintf(STDERR_FILENO, "tsh: bad substitution\n");
        free(name);
        return -1;
    }
    char op = inner[op_pos];
    if (op != '-' && op != '=' && op != '+' && op != '?') {
        dprintf(STDERR_FILENO, "tsh: bad substitution\n");
        free(name);
        return -1;
    }

    const char *word_raw = inner + op_pos + 1;
    size_t word_len = inner_len - (op_pos + 1);

    const char *val = NULL;
    int is_set = lookup_special_or_var(sh, name, &val, tmp, sizeof(tmp));
    int is_null_or_unset = (!is_set || (colon && val && val[0] == '\0'));

    if (op == '+') {
        if (!is_null_or_unset) {
            free(name);
            return expand_fragment(sh, word_raw, word_len, in_dquote, 0, eb);
        }
        free(name);
        return 0;
    }

    if (!is_null_or_unset) {
        int rc = exp_buf_push_str(eb, val ? val : "", q);
        free(name);
        return rc;
    }

    exp_buf_t wbuf;
    exp_buf_init(&wbuf);
    if (expand_fragment(sh, word_raw, word_len, in_dquote, 1, &wbuf) != 0) {
        exp_buf_free(&wbuf);
        free(name);
        return -1;
    }
    const char *wstr = wbuf.text ? wbuf.text : "";

    if (op == '?') {
        dprintf(STDERR_FILENO, "tsh: %s: %s\n", name,
                wstr[0] ? wstr : "parameter null or not set");
        exp_buf_free(&wbuf);
        free(name);
        return -1;
    }

    if (op == '=') {
        if (!tsh_is_valid_name(name)) {
            dprintf(STDERR_FILENO, "tsh: %s: cannot assign in parameter expansion\n", name);
            exp_buf_free(&wbuf);
            free(name);
            return -1;
        }
        var_set(sh, name, wstr, 0);
    }

    int rc = exp_buf_push_str(eb, wstr, q);
    exp_buf_free(&wbuf);
    free(name);
    return rc;
}

static int run_cmdsub_into_buf(tsh_state_t *sh, const char *cmd, int in_dquote, exp_buf_t *eb)
{
    char *out = NULL;
    int st = 0;
    if (exec_command_subst(sh, cmd, &out, &st) != 0) {
        free(out);
        return -1;
    }
    sh->last_status = st;
    eb->cmdsub_ran = 1;
    if (out) {
        size_t olen = strlen(out);
        while (olen > 0 && out[olen - 1] == '\n')
            olen--;
        out[olen] = '\0';
        uint8_t q = in_dquote ? 1 : 0;
        int rc = exp_buf_push_str(eb, out, q);
        free(out);
        return rc;
    }
    return 0;
}

static size_t find_matching_paren(const char *s, size_t start, size_t limit)
{
    int depth = 1;
    size_t i = start;
    while (i < limit && depth > 0) {
        if (s[i] == '\\' && i + 1 < limit) {
            i += 2;
        } else if (s[i] == '\'') {
            i++;
            while (i < limit && s[i] != '\'')
                i++;
            if (i < limit)
                i++;
        } else if (s[i] == '"') {
            i++;
            while (i < limit && s[i] != '"') {
                if (s[i] == '\\' && i + 1 < limit)
                    i += 2;
                else
                    i++;
            }
            if (i < limit)
                i++;
        } else if (s[i] == '(') {
            depth++;
            i++;
        } else if (s[i] == ')') {
            depth--;
            if (depth == 0)
                return i;
            i++;
        } else {
            i++;
        }
    }
    return limit;
}

static size_t find_matching_brace(const char *s, size_t start, size_t limit)
{
    int depth = 1;
    size_t i = start;
    while (i < limit && depth > 0) {
        if (s[i] == '\\' && i + 1 < limit) {
            i += 2;
        } else if (s[i] == '\'') {
            i++;
            while (i < limit && s[i] != '\'')
                i++;
            if (i < limit)
                i++;
        } else if (s[i] == '"') {
            i++;
            while (i < limit && s[i] != '"') {
                if (s[i] == '\\' && i + 1 < limit)
                    i += 2;
                else
                    i++;
            }
            if (i < limit)
                i++;
        } else if (s[i] == '{') {
            depth++;
            i++;
        } else if (s[i] == '}') {
            depth--;
            if (depth == 0)
                return i;
            i++;
        } else {
            i++;
        }
    }
    return limit;
}

static int expand_fragment(tsh_state_t *sh, const char *raw, size_t len,
                           int in_dquote, int heredoc_mode, exp_buf_t *eb)
{
    size_t i = 0;
    while (i < len) {
        char c = raw[i];

        if (!in_dquote && !heredoc_mode && c == '\'') {
            eb->had_quotes = 1;
            i++;
            while (i < len && raw[i] != '\'') {
                if (exp_buf_push(eb, raw[i], 1) != 0)
                    return -1;
                i++;
            }
            if (i < len && raw[i] == '\'')
                i++;
            continue;
        }

        if (!in_dquote && !heredoc_mode && c == '"') {
            eb->had_quotes = 1;
            i++;
            size_t start = i;
            while (i < len && raw[i] != '"') {
                if (raw[i] == '\\' && i + 1 < len)
                    i += 2;
                else if (raw[i] == '$' && i + 1 < len && raw[i + 1] == '(') {
                    size_t endp = find_matching_paren(raw, i + 2, len);
                    i = (endp < len) ? endp + 1 : len;
                } else if (raw[i] == '$' && i + 1 < len && raw[i + 1] == '{') {
                    size_t endb = find_matching_brace(raw, i + 2, len);
                    i = (endb < len) ? endb + 1 : len;
                } else if (raw[i] == '`') {
                    i++;
                    while (i < len && raw[i] != '`') {
                        if (raw[i] == '\\' && i + 1 < len)
                            i += 2;
                        else
                            i++;
                    }
                    if (i < len)
                        i++;
                } else {
                    i++;
                }
            }
            if (expand_fragment(sh, raw + start, i - start, 1, 0, eb) != 0)
                return -1;
            if (i < len && raw[i] == '"')
                i++;
            continue;
        }

        if (c == '\\' && i + 1 < len) {
            char next = raw[i + 1];
            if (in_dquote || heredoc_mode) {
                if (next == '$' || next == '`' || next == '\\' ||
                    (next == '"' && !heredoc_mode)) {
                    if (exp_buf_push(eb, next, 1) != 0)
                        return -1;
                    i += 2;
                    continue;
                }
            } else {
                eb->had_quotes = 1;
                if (exp_buf_push(eb, next, 1) != 0)
                    return -1;
                i += 2;
                continue;
            }
        }

        if (c == '`') {
            i++;
            tsh_sbuf_t cmd;
            tsh_sbuf_init(&cmd);
            while (i < len && raw[i] != '`') {
                if (raw[i] == '\\' && i + 1 < len) {
                    char nx = raw[i + 1];
                    if (nx == '$' || nx == '`' || nx == '\\' || (in_dquote && nx == '"')) {
                        tsh_sbuf_push_char(&cmd, nx);
                        i += 2;
                        continue;
                    }
                }
                tsh_sbuf_push_char(&cmd, raw[i++]);
            }
            if (i < len && raw[i] == '`')
                i++;
            char *cmd_str = tsh_sbuf_take(&cmd);
            int rc = run_cmdsub_into_buf(sh, cmd_str, in_dquote, eb);
            free(cmd_str);
            if (rc != 0)
                return -1;
            continue;
        }

        if (c == '$') {
            if (i + 1 >= len) {
                if (exp_buf_push(eb, '$', in_dquote ? 1 : 0) != 0)
                    return -1;
                i++;
                continue;
            }

            if (raw[i + 1] == '(' && i + 2 < len && raw[i + 2] == '(') {
                size_t close_idx = len;
                int depth = 2;
                size_t k = i + 3;
                while (k < len) {
                    if (raw[k] == '(')
                        depth++;
                    else if (raw[k] == ')') {
                        depth--;
                        if (depth == 1 && k + 1 < len && raw[k + 1] == ')') {
                            close_idx = k;
                            break;
                        }
                    }
                    k++;
                }
                if (close_idx < len) {
                    char *expr = tsh_strndup(raw + i + 3, close_idx - (i + 3));
                    long long val = 0;
                    int rc = expr ? expand_arith_eval(sh, expr, &val) : -1;
                    free(expr);
                    if (rc != 0)
                        return -1;
                    char num[32];
                    snprintf(num, sizeof(num), "%lld", val);
                    if (exp_buf_push_str(eb, num, in_dquote ? 1 : 0) != 0)
                        return -1;
                    i = close_idx + 2;
                    continue;
                }
            }

            if (raw[i + 1] == '(') {
                size_t endp = find_matching_paren(raw, i + 2, len);
                char *cmd = tsh_strndup(raw + i + 2, endp - (i + 2));
                int rc = cmd ? run_cmdsub_into_buf(sh, cmd, in_dquote, eb) : -1;
                free(cmd);
                if (rc != 0)
                    return -1;
                i = (endp < len) ? endp + 1 : len;
                continue;
            }

            if (raw[i + 1] == '{') {
                size_t endb = find_matching_brace(raw, i + 2, len);
                int rc = expand_braced_param(sh, raw + i + 2, endb - (i + 2), in_dquote, eb);
                if (rc != 0)
                    return -1;
                i = (endb < len) ? endb + 1 : len;
                continue;
            }

            char nx = raw[i + 1];
            if (nx == '@' || nx == '*') {
                if (append_at_or_star(sh, nx == '@', in_dquote, eb) != 0)
                    return -1;
                i += 2;
                continue;
            }
            if (nx == '?' || nx == '$' || nx == '!' || nx == '#' || isdigit((unsigned char)nx)) {
                char name[2] = { nx, '\0' };
                char tmp[64];
                const char *val = NULL;
                (void)lookup_special_or_var(sh, name, &val, tmp, sizeof(tmp));
                if (exp_buf_push_str(eb, val ? val : "", in_dquote ? 1 : 0) != 0)
                    return -1;
                i += 2;
                continue;
            }
            if (isalpha((unsigned char)nx) || nx == '_') {
                size_t start = i + 1;
                size_t end = start + 1;
                while (end < len && (isalnum((unsigned char)raw[end]) || raw[end] == '_'))
                    end++;
                char *name = tsh_strndup(raw + start, end - start);
                if (!name)
                    return -1;
                const char *val = var_get(sh, name);
                if (!val && sh->flag_nounset) {
                    dprintf(STDERR_FILENO, "tsh: %s: unbound variable\n", name);
                    free(name);
                    return -1;
                }
                free(name);
                if (exp_buf_push_str(eb, val ? val : "", in_dquote ? 1 : 0) != 0)
                    return -1;
                i = end;
                continue;
            }

            if (exp_buf_push(eb, '$', in_dquote ? 1 : 0) != 0)
                return -1;
            i++;
            continue;
        }

        if (exp_buf_push(eb, c, in_dquote ? 1 : 0) != 0)
            return -1;
        i++;
    }
    return 0;
}

static int apply_tilde_prefix(tsh_state_t *sh, const char *raw, size_t *offset_out, exp_buf_t *eb)
{
    *offset_out = 0;
    if (raw[0] == '~' && (raw[1] == '\0' || raw[1] == '/')) {
        const char *home = var_get(sh, "HOME");
        if (!home || !home[0])
            home = "/";
        if (exp_buf_push_str(eb, home, 1) != 0)
            return -1;
        *offset_out = 1;
    }
    return 0;
}

/* ---- Pathname Globbing ---- */

static int has_unquoted_glob(const char *s, const uint8_t *q, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        if (!q[i] && (s[i] == '*' || s[i] == '?' || s[i] == '['))
            return 1;
    }
    return 0;
}

typedef struct glob_seg {
    char *pat;
    uint8_t *qmask;
    size_t len;
} glob_seg_t;

static int cmp_str_ptr(const void *a, const void *b)
{
    const char * const *sa = (const char * const *)a;
    const char * const *sb = (const char * const *)b;
    return strcmp(*sa, *sb);
}

static void glob_walk(const char *prefix, const glob_seg_t *segs, int idx, int count,
                      tsh_strvec_t *matches)
{
    if (idx == count) {
        tsh_strvec_push(matches, prefix);
        return;
    }

    const glob_seg_t *seg = &segs[idx];
    int is_last = (idx == count - 1);

    if (seg->len == 0) {
        if (is_last) {
            tsh_strvec_push(matches, prefix[0] ? prefix : "/");
        } else {
            glob_walk(prefix[0] ? prefix : "/", segs, idx + 1, count, matches);
        }
        return;
    }

    if (!has_unquoted_glob(seg->pat, seg->qmask, seg->len)) {
        tsh_sbuf_t next;
        tsh_sbuf_init(&next);
        if (prefix[0]) {
            tsh_sbuf_push_str(&next, prefix);
            if (strcmp(prefix, "/") != 0)
                tsh_sbuf_push_char(&next, '/');
        }
        tsh_sbuf_push_str(&next, seg->pat);
        char *npath = tsh_sbuf_take(&next);
        struct stat st;
        if (is_last) {
            if (lstat(npath, &st) == 0)
                tsh_strvec_push(matches, npath);
        } else if (stat(npath, &st) == 0 && S_ISDIR(st.st_mode)) {
            glob_walk(npath, segs, idx + 1, count, matches);
        }
        free(npath);
        return;
    }

    const char *dir_to_open = prefix[0] ? prefix : ".";
    DIR *d = opendir(dir_to_open);
    if (!d)
        return;

    int match_dot = (seg->pat[0] == '.');
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.' && !match_dot)
            continue;
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
            if (!match_dot)
                continue;
        }
        if (!tsh_fnmatch(seg->pat, seg->qmask, de->d_name))
            continue;

        tsh_sbuf_t next;
        tsh_sbuf_init(&next);
        if (prefix[0]) {
            tsh_sbuf_push_str(&next, prefix);
            if (strcmp(prefix, "/") != 0)
                tsh_sbuf_push_char(&next, '/');
        }
        tsh_sbuf_push_str(&next, de->d_name);
        char *npath = tsh_sbuf_take(&next);

        if (is_last) {
            tsh_strvec_push_take(matches, npath);
        } else {
            struct stat st;
            if (stat(npath, &st) == 0 && S_ISDIR(st.st_mode))
                glob_walk(npath, segs, idx + 1, count, matches);
            free(npath);
        }
    }
    closedir(d);
}

static void glob_field(const char *text, const uint8_t *qmask, size_t len, tsh_strvec_t *out)
{
    if (!has_unquoted_glob(text, qmask, len)) {
        tsh_strvec_push(out, text);
        return;
    }

    int seg_cap = 16;
    int seg_count = 0;
    glob_seg_t *segs = (glob_seg_t *)calloc((size_t)seg_cap, sizeof(glob_seg_t));
    if (!segs) {
        tsh_strvec_push(out, text);
        return;
    }

    int abs_path = (len > 0 && text[0] == '/');
    size_t i = abs_path ? 1 : 0;

    while (i <= len) {
        size_t start = i;
        while (i < len && text[i] != '/')
            i++;
        size_t slen = i - start;

        if (seg_count >= seg_cap) {
            seg_cap *= 2;
            glob_seg_t *ns = (glob_seg_t *)realloc(segs, (size_t)seg_cap * sizeof(glob_seg_t));
            if (!ns)
                break;
            segs = ns;
        }
        segs[seg_count].pat = tsh_strndup(text + start, slen);
        segs[seg_count].qmask = (uint8_t *)malloc(slen + 1);
        if (segs[seg_count].qmask) {
            if (slen > 0)
                memcpy(segs[seg_count].qmask, qmask + start, slen);
            segs[seg_count].qmask[slen] = 0;
        }
        segs[seg_count].len = slen;
        seg_count++;

        if (i >= len)
            break;
        i++;
    }

    tsh_strvec_t matches;
    tsh_strvec_init(&matches);
    glob_walk(abs_path ? "/" : "", segs, 0, seg_count, &matches);

    for (int k = 0; k < seg_count; k++) {
        free(segs[k].pat);
        free(segs[k].qmask);
    }
    free(segs);

    if (matches.count == 0) {
        tsh_strvec_free(&matches);
        tsh_strvec_push(out, text);
        return;
    }

    qsort(matches.items, (size_t)matches.count, sizeof(char *), cmp_str_ptr);
    for (int k = 0; k < matches.count; k++)
        tsh_strvec_push_take(out, matches.items[k]);
    free(matches.items);
}

static int is_ifs_char(char c, const char *ifs)
{
    for (size_t i = 0; ifs[i]; i++) {
        if (ifs[i] == c)
            return 1;
    }
    return 0;
}

static int is_ifs_ws(char c, const char *ifs)
{
    return (c == ' ' || c == '\t' || c == '\n') && is_ifs_char(c, ifs);
}

int expand_word_to_fields(tsh_state_t *sh, const char *raw, tsh_strvec_t *out, int *cmdsub_ran)
{
    if (cmdsub_ran)
        *cmdsub_ran = 0;
    if (!raw)
        return 0;

    exp_buf_t eb;
    exp_buf_init(&eb);

    size_t off = 0;
    if (apply_tilde_prefix(sh, raw, &off, &eb) != 0) {
        exp_buf_free(&eb);
        return -1;
    }
    if (expand_fragment(sh, raw + off, strlen(raw + off), 0, 0, &eb) != 0) {
        exp_buf_free(&eb);
        return -1;
    }

    if (cmdsub_ran && eb.cmdsub_ran)
        *cmdsub_ran = 1;

    if (eb.len == 0) {
        if (eb.had_quotes && !eb.had_at_empty)
            tsh_strvec_push(out, "");
        exp_buf_free(&eb);
        return 0;
    }

    const char *ifs = var_get(sh, "IFS");
    if (!ifs)
        ifs = " \t\n";

    exp_buf_t cur;
    exp_buf_init(&cur);
    int cur_has_content = 0;

    for (size_t i = 0; i < eb.len; i++) {
        uint8_t q = eb.qmask[i];
        char c = eb.text[i];

        if (q == 2) {
            glob_field(cur.text ? cur.text : "", cur.qmask ? cur.qmask : (const uint8_t *)"",
                       cur.len, out);
            exp_buf_free(&cur);
            exp_buf_init(&cur);
            cur_has_content = 1;
            continue;
        }

        if (q == 0 && ifs[0] && is_ifs_char(c, ifs)) {
            if (cur_has_content || cur.len > 0) {
                glob_field(cur.text ? cur.text : "", cur.qmask ? cur.qmask : (const uint8_t *)"",
                           cur.len, out);
                exp_buf_free(&cur);
                exp_buf_init(&cur);
                cur_has_content = 0;
            }
            while (i + 1 < eb.len && eb.qmask[i + 1] == 0 && is_ifs_ws(eb.text[i + 1], ifs))
                i++;
            if (!is_ifs_ws(c, ifs)) {
                while (i + 1 < eb.len && eb.qmask[i + 1] == 0 && is_ifs_ws(eb.text[i + 1], ifs))
                    i++;
            }
            continue;
        }

        if (exp_buf_push(&cur, c, q) != 0) {
            exp_buf_free(&cur);
            exp_buf_free(&eb);
            return -1;
        }
        cur_has_content = 1;
    }

    if (cur_has_content || cur.len > 0 || eb.had_quotes) {
        glob_field(cur.text ? cur.text : "", cur.qmask ? cur.qmask : (const uint8_t *)"",
                   cur.len, out);
    }

    exp_buf_free(&cur);
    exp_buf_free(&eb);
    return 0;
}

int expand_word_nosplit(tsh_state_t *sh, const char *raw, char **out, int *cmdsub_ran)
{
    if (cmdsub_ran)
        *cmdsub_ran = 0;
    if (!raw) {
        *out = tsh_strdup("");
        return 0;
    }

    exp_buf_t eb;
    exp_buf_init(&eb);

    size_t off = 0;
    if (apply_tilde_prefix(sh, raw, &off, &eb) != 0) {
        exp_buf_free(&eb);
        return -1;
    }
    if (expand_fragment(sh, raw + off, strlen(raw + off), 0, 0, &eb) != 0) {
        exp_buf_free(&eb);
        return -1;
    }

    if (cmdsub_ran && eb.cmdsub_ran)
        *cmdsub_ran = 1;

    *out = eb.text ? eb.text : tsh_strdup("");
    eb.text = NULL;
    exp_buf_free(&eb);
    return 0;
}

int expand_heredoc_body(tsh_state_t *sh, const char *raw, char **out)
{
    if (!raw) {
        *out = tsh_strdup("");
        return 0;
    }
    exp_buf_t eb;
    exp_buf_init(&eb);
    if (expand_fragment(sh, raw, strlen(raw), 1, 1, &eb) != 0) {
        exp_buf_free(&eb);
        return -1;
    }
    *out = eb.text ? eb.text : tsh_strdup("");
    eb.text = NULL;
    exp_buf_free(&eb);
    return 0;
}

int expand_pattern_word(tsh_state_t *sh, const char *raw, char **pat_out, uint8_t **qmask_out)
{
    if (!raw) {
        *pat_out = tsh_strdup("");
        *qmask_out = (uint8_t *)calloc(1, 1);
        return 0;
    }
    exp_buf_t eb;
    exp_buf_init(&eb);
    size_t off = 0;
    if (apply_tilde_prefix(sh, raw, &off, &eb) != 0 ||
        expand_fragment(sh, raw + off, strlen(raw + off), 0, 0, &eb) != 0) {
        exp_buf_free(&eb);
        return -1;
    }
    *pat_out = eb.text ? eb.text : tsh_strdup("");
    *qmask_out = eb.qmask ? eb.qmask : (uint8_t *)calloc(1, 1);
    eb.text = NULL;
    eb.qmask = NULL;
    exp_buf_free(&eb);
    return 0;
}
