/*
 * Project Tsukasa - tsh Command Line Lexer and Recursive-Descent Parser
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

#include "parser.h"
#include "util.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <ctype.h>

typedef enum tok_type {
    TOK_EOF = 0,
    TOK_NEWLINE,
    TOK_WORD,
    TOK_IO_NUMBER,
    TOK_SEMI,        /* ; */
    TOK_DSEMI,       /* ;; */
    TOK_AMP,         /* & */
    TOK_AND,         /* && */
    TOK_PIPE,        /* | */
    TOK_OR,          /* || */
    TOK_LPAREN,      /* ( */
    TOK_RPAREN,      /* ) */
    TOK_LT,          /* < */
    TOK_GT,          /* > */
    TOK_DGT,         /* >> */
    TOK_DLT,         /* << */
    TOK_DLT_DASH,    /* <<- */
    TOK_LT_AMP,      /* <& */
    TOK_GT_AMP,      /* >& */
    TOK_AMP_GT,      /* &> */
    TOK_AMP_DGT      /* &>> */
} tok_type_t;

typedef struct token {
    tok_type_t type;
    char *text;
    int quoted;
    int heredoc_idx;
} token_t;

typedef struct pending_heredoc {
    char *delim;
    int strip_tabs;
    int expand;
    char *body;
    int collected;
} pending_heredoc_t;

typedef struct lexer {
    token_t *tokens;
    int count;
    int cap;
    pending_heredoc_t *heredocs;
    int hd_count;
    int hd_cap;
    int incomplete;
    int syntax_err;
} lexer_t;

static void lexer_free(lexer_t *lx)
{
    for (int i = 0; i < lx->count; i++)
        free(lx->tokens[i].text);
    free(lx->tokens);
    for (int i = 0; i < lx->hd_count; i++) {
        free(lx->heredocs[i].delim);
        free(lx->heredocs[i].body);
    }
    free(lx->heredocs);
    memset(lx, 0, sizeof(*lx));
}

static int lexer_push(lexer_t *lx, tok_type_t type, const char *text, int quoted)
{
    if (lx->count >= lx->cap) {
        int ncap = lx->cap ? lx->cap * 2 : 64;
        token_t *nt = (token_t *)realloc(lx->tokens, (size_t)ncap * sizeof(token_t));
        if (!nt)
            return -1;
        lx->tokens = nt;
        lx->cap = ncap;
    }
    lx->tokens[lx->count].type = type;
    lx->tokens[lx->count].text = text ? tsh_strdup(text) : NULL;
    lx->tokens[lx->count].quoted = quoted;
    lx->tokens[lx->count].heredoc_idx = -1;
    lx->count++;
    return 0;
}

static int lexer_add_heredoc(lexer_t *lx, const char *raw_delim, int strip_tabs)
{
    if (lx->hd_count >= lx->hd_cap) {
        int ncap = lx->hd_cap ? lx->hd_cap * 2 : 8;
        pending_heredoc_t *nh = (pending_heredoc_t *)realloc(
            lx->heredocs, (size_t)ncap * sizeof(pending_heredoc_t));
        if (!nh)
            return -1;
        lx->heredocs = nh;
        lx->hd_cap = ncap;
    }

    tsh_sbuf_t clean;
    tsh_sbuf_init(&clean);
    int was_quoted = 0;
    for (size_t i = 0; raw_delim[i]; i++) {
        char c = raw_delim[i];
        if (c == '\'' || c == '"') {
            was_quoted = 1;
        } else if (c == '\\' && raw_delim[i + 1]) {
            was_quoted = 1;
            tsh_sbuf_push_char(&clean, raw_delim[++i]);
        } else {
            tsh_sbuf_push_char(&clean, c);
        }
    }

    int idx = lx->hd_count++;
    lx->heredocs[idx].delim = tsh_sbuf_take(&clean);
    lx->heredocs[idx].strip_tabs = strip_tabs;
    lx->heredocs[idx].expand = was_quoted ? 0 : 1;
    lx->heredocs[idx].body = NULL;
    lx->heredocs[idx].collected = 0;
    return idx;
}

static int is_op_start(char c)
{
    return (c == ';' || c == '&' || c == '|' || c == '(' || c == ')' ||
            c == '<' || c == '>' || c == '\n');
}

static int scan_dollar(const char *src, size_t *pos, tsh_sbuf_t *sb, lexer_t *lx);

static int scan_backtick(const char *src, size_t *pos, tsh_sbuf_t *sb, lexer_t *lx)
{
    size_t i = *pos;
    tsh_sbuf_push_char(sb, src[i++]); /* '`' */
    while (src[i]) {
        if (src[i] == '\\' && src[i + 1]) {
            tsh_sbuf_push_char(sb, src[i++]);
            tsh_sbuf_push_char(sb, src[i++]);
            continue;
        }
        if (src[i] == '`') {
            tsh_sbuf_push_char(sb, src[i++]);
            *pos = i;
            return 0;
        }
        tsh_sbuf_push_char(sb, src[i++]);
    }
    lx->incomplete = 1;
    *pos = i;
    return -1;
}

static int scan_dquote(const char *src, size_t *pos, tsh_sbuf_t *sb, lexer_t *lx)
{
    size_t i = *pos;
    tsh_sbuf_push_char(sb, src[i++]); /* '"' */
    while (src[i]) {
        if (src[i] == '\\' && src[i + 1]) {
            if (src[i + 1] == '\n') {
                i += 2;
                continue;
            }
            tsh_sbuf_push_char(sb, src[i++]);
            tsh_sbuf_push_char(sb, src[i++]);
            continue;
        }
        if (src[i] == '"') {
            tsh_sbuf_push_char(sb, src[i++]);
            *pos = i;
            return 0;
        }
        if (src[i] == '$') {
            if (scan_dollar(src, &i, sb, lx) != 0) {
                *pos = i;
                return -1;
            }
            continue;
        }
        if (src[i] == '`') {
            if (scan_backtick(src, &i, sb, lx) != 0) {
                *pos = i;
                return -1;
            }
            continue;
        }
        tsh_sbuf_push_char(sb, src[i++]);
    }
    lx->incomplete = 1;
    *pos = i;
    return -1;
}

static int scan_squote(const char *src, size_t *pos, tsh_sbuf_t *sb, lexer_t *lx)
{
    size_t i = *pos;
    tsh_sbuf_push_char(sb, src[i++]); /* '\'' */
    while (src[i]) {
        char c = src[i++];
        tsh_sbuf_push_char(sb, c);
        if (c == '\'') {
            *pos = i;
            return 0;
        }
    }
    lx->incomplete = 1;
    *pos = i;
    return -1;
}

static int scan_dollar(const char *src, size_t *pos, tsh_sbuf_t *sb, lexer_t *lx)
{
    size_t i = *pos;
    tsh_sbuf_push_char(sb, src[i++]); /* '$' */

    if (src[i] == '{') {
        int depth = 1;
        tsh_sbuf_push_char(sb, src[i++]);
        while (src[i] && depth > 0) {
            if (src[i] == '\\' && src[i + 1]) {
                tsh_sbuf_push_char(sb, src[i++]);
                tsh_sbuf_push_char(sb, src[i++]);
            } else if (src[i] == '\'') {
                if (scan_squote(src, &i, sb, lx) != 0) {
                    *pos = i;
                    return -1;
                }
            } else if (src[i] == '"') {
                if (scan_dquote(src, &i, sb, lx) != 0) {
                    *pos = i;
                    return -1;
                }
            } else if (src[i] == '$') {
                if (scan_dollar(src, &i, sb, lx) != 0) {
                    *pos = i;
                    return -1;
                }
            } else if (src[i] == '`') {
                if (scan_backtick(src, &i, sb, lx) != 0) {
                    *pos = i;
                    return -1;
                }
            } else if (src[i] == '{') {
                depth++;
                tsh_sbuf_push_char(sb, src[i++]);
            } else if (src[i] == '}') {
                depth--;
                tsh_sbuf_push_char(sb, src[i++]);
            } else {
                tsh_sbuf_push_char(sb, src[i++]);
            }
        }
        if (depth > 0) {
            lx->incomplete = 1;
            *pos = i;
            return -1;
        }
        *pos = i;
        return 0;
    }

    if (src[i] == '(') {
        int depth = 1;
        tsh_sbuf_push_char(sb, src[i++]);
        while (src[i] && depth > 0) {
            if (src[i] == '\\' && src[i + 1]) {
                if (src[i + 1] == '\n') {
                    i += 2;
                    continue;
                }
                tsh_sbuf_push_char(sb, src[i++]);
                tsh_sbuf_push_char(sb, src[i++]);
            } else if (src[i] == '\'') {
                if (scan_squote(src, &i, sb, lx) != 0) {
                    *pos = i;
                    return -1;
                }
            } else if (src[i] == '"') {
                if (scan_dquote(src, &i, sb, lx) != 0) {
                    *pos = i;
                    return -1;
                }
            } else if (src[i] == '$') {
                if (scan_dollar(src, &i, sb, lx) != 0) {
                    *pos = i;
                    return -1;
                }
            } else if (src[i] == '`') {
                if (scan_backtick(src, &i, sb, lx) != 0) {
                    *pos = i;
                    return -1;
                }
            } else if (src[i] == '(') {
                depth++;
                tsh_sbuf_push_char(sb, src[i++]);
            } else if (src[i] == ')') {
                depth--;
                tsh_sbuf_push_char(sb, src[i++]);
            } else if (src[i] == '#' && (i == 0 || isspace((unsigned char)src[i - 1]) ||
                       src[i - 1] == '(' || src[i - 1] == ';' || src[i - 1] == '\n')) {
                while (src[i] && src[i] != '\n')
                    tsh_sbuf_push_char(sb, src[i++]);
            } else {
                tsh_sbuf_push_char(sb, src[i++]);
            }
        }
        if (depth > 0) {
            lx->incomplete = 1;
            *pos = i;
            return -1;
        }
        *pos = i;
        return 0;
    }

    *pos = i;
    return 0;
}

static int collect_pending_heredocs(lexer_t *lx, const char *src, size_t *pos)
{
    for (int h = 0; h < lx->hd_count; h++) {
        if (lx->heredocs[h].collected)
            continue;

        tsh_sbuf_t body;
        tsh_sbuf_init(&body);
        int found = 0;

        while (src[*pos]) {
            size_t line_start = *pos;
            while (src[*pos] && src[*pos] != '\n')
                (*pos)++;
            size_t line_end = *pos;
            if (src[*pos] == '\n')
                (*pos)++;

            size_t cmp_start = line_start;
            if (lx->heredocs[h].strip_tabs) {
                while (cmp_start < line_end && src[cmp_start] == '\t')
                    cmp_start++;
            }

            size_t line_len = line_end - cmp_start;
            size_t dlen = strlen(lx->heredocs[h].delim);
            if (line_len == dlen &&
                memcmp(src + cmp_start, lx->heredocs[h].delim, dlen) == 0) {
                found = 1;
                break;
            }

            tsh_sbuf_push_mem(&body, src + cmp_start, line_len);
            tsh_sbuf_push_char(&body, '\n');
        }

        if (!found) {
            tsh_sbuf_free(&body);
            lx->incomplete = 1;
            return -1;
        }

        lx->heredocs[h].body = tsh_sbuf_take(&body);
        lx->heredocs[h].collected = 1;
    }
    return 0;
}

static int tokenize(const char *src, lexer_t *lx)
{
    memset(lx, 0, sizeof(*lx));
    size_t i = 0;

    while (src[i]) {
        if (src[i] == '\\' && src[i + 1] == '\n') {
            i += 2;
            continue;
        }
        if (src[i] == '\\' && src[i + 1] == '\0') {
            lx->incomplete = 1;
            return -1;
        }

        if (src[i] == ' ' || src[i] == '\t' || src[i] == '\r') {
            i++;
            continue;
        }

        if (src[i] == '#') {
            while (src[i] && src[i] != '\n')
                i++;
            continue;
        }

        if (src[i] == '\n') {
            lexer_push(lx, TOK_NEWLINE, "\n", 0);
            i++;
            if (lx->hd_count > 0) {
                if (collect_pending_heredocs(lx, src, &i) != 0)
                    return -1;
            }
            continue;
        }

        if (is_op_start(src[i])) {
            if (src[i] == ';' && src[i + 1] == ';') {
                lexer_push(lx, TOK_DSEMI, ";;", 0);
                i += 2;
            } else if (src[i] == ';') {
                lexer_push(lx, TOK_SEMI, ";", 0);
                i++;
            } else if (src[i] == '&' && src[i + 1] == '&') {
                lexer_push(lx, TOK_AND, "&&", 0);
                i += 2;
            } else if (src[i] == '&' && src[i + 1] == '>' && src[i + 2] == '>') {
                lexer_push(lx, TOK_AMP_DGT, "&>>", 0);
                i += 3;
            } else if (src[i] == '&' && src[i + 1] == '>') {
                lexer_push(lx, TOK_AMP_GT, "&>", 0);
                i += 2;
            } else if (src[i] == '&') {
                lexer_push(lx, TOK_AMP, "&", 0);
                i++;
            } else if (src[i] == '|' && src[i + 1] == '|') {
                lexer_push(lx, TOK_OR, "||", 0);
                i += 2;
            } else if (src[i] == '|') {
                lexer_push(lx, TOK_PIPE, "|", 0);
                i++;
            } else if (src[i] == '(') {
                lexer_push(lx, TOK_LPAREN, "(", 0);
                i++;
            } else if (src[i] == ')') {
                lexer_push(lx, TOK_RPAREN, ")", 0);
                i++;
            } else if (src[i] == '<' && src[i + 1] == '<' && src[i + 2] == '-') {
                lexer_push(lx, TOK_DLT_DASH, "<<-", 0);
                i += 3;
            } else if (src[i] == '<' && src[i + 1] == '<') {
                lexer_push(lx, TOK_DLT, "<<", 0);
                i += 2;
            } else if (src[i] == '<' && src[i + 1] == '&') {
                lexer_push(lx, TOK_LT_AMP, "<&", 0);
                i += 2;
            } else if (src[i] == '<') {
                lexer_push(lx, TOK_LT, "<", 0);
                i++;
            } else if (src[i] == '>' && src[i + 1] == '>') {
                lexer_push(lx, TOK_DGT, ">>", 0);
                i += 2;
            } else if (src[i] == '>' && src[i + 1] == '&') {
                lexer_push(lx, TOK_GT_AMP, ">&", 0);
                i += 2;
            } else if (src[i] == '>') {
                lexer_push(lx, TOK_GT, ">", 0);
                i++;
            }
            continue;
        }

        tsh_sbuf_t wb;
        tsh_sbuf_init(&wb);
        int quoted = 0;
        int all_digits = 1;

        while (src[i]) {
            if (src[i] == '\\' && src[i + 1] == '\n') {
                i += 2;
                continue;
            }
            if (src[i] == '\\') {
                if (!src[i + 1]) {
                    tsh_sbuf_free(&wb);
                    lx->incomplete = 1;
                    return -1;
                }
                quoted = 1;
                all_digits = 0;
                tsh_sbuf_push_char(&wb, src[i++]);
                tsh_sbuf_push_char(&wb, src[i++]);
                continue;
            }
            if (src[i] == '\'') {
                quoted = 1;
                all_digits = 0;
                if (scan_squote(src, &i, &wb, lx) != 0) {
                    tsh_sbuf_free(&wb);
                    return -1;
                }
                continue;
            }
            if (src[i] == '"') {
                quoted = 1;
                all_digits = 0;
                if (scan_dquote(src, &i, &wb, lx) != 0) {
                    tsh_sbuf_free(&wb);
                    return -1;
                }
                continue;
            }
            if (src[i] == '$') {
                all_digits = 0;
                if (scan_dollar(src, &i, &wb, lx) != 0) {
                    tsh_sbuf_free(&wb);
                    return -1;
                }
                continue;
            }
            if (src[i] == '`') {
                all_digits = 0;
                if (scan_backtick(src, &i, &wb, lx) != 0) {
                    tsh_sbuf_free(&wb);
                    return -1;
                }
                continue;
            }
            if (src[i] == ' ' || src[i] == '\t' || src[i] == '\r' || is_op_start(src[i]))
                break;

            if (!isdigit((unsigned char)src[i]))
                all_digits = 0;
            tsh_sbuf_push_char(&wb, src[i++]);
        }

        char *word = tsh_sbuf_take(&wb);
        if (all_digits && word[0] && (src[i] == '<' || src[i] == '>')) {
            lexer_push(lx, TOK_IO_NUMBER, word, 0);
            free(word);
        } else {
            /* If previous token was << or <<-, queue a heredoc entry immediately. */
            int hd_idx = -1;
            if (lx->count > 0 &&
                (lx->tokens[lx->count - 1].type == TOK_DLT ||
                 lx->tokens[lx->count - 1].type == TOK_DLT_DASH)) {
                int strip = (lx->tokens[lx->count - 1].type == TOK_DLT_DASH);
                hd_idx = lexer_add_heredoc(lx, word, strip);
            }
            lexer_push(lx, TOK_WORD, word, quoted);
            if (hd_idx >= 0)
                lx->tokens[lx->count - 1].heredoc_idx = hd_idx;
            free(word);
        }
    }

    for (int h = 0; h < lx->hd_count; h++) {
        if (!lx->heredocs[h].collected) {
            lx->incomplete = 1;
            return -1;
        }
    }

    lexer_push(lx, TOK_EOF, "", 0);
    return 0;
}

typedef struct parser {
    lexer_t *lx;
    int pos;
    int incomplete;
    int err;
} parser_t;

static token_t *peek(parser_t *p)
{
    if (p->pos >= p->lx->count)
        return &p->lx->tokens[p->lx->count - 1];
    return &p->lx->tokens[p->pos];
}

static token_t *peek_at(parser_t *p, int offset)
{
    int idx = p->pos + offset;
    if (idx < 0)
        idx = 0;
    if (idx >= p->lx->count)
        idx = p->lx->count - 1;
    return &p->lx->tokens[idx];
}

static void advance(parser_t *p)
{
    if (p->pos < p->lx->count - 1)
        p->pos++;
}

static void skip_newlines(parser_t *p)
{
    while (peek(p)->type == TOK_NEWLINE)
        advance(p);
}

static int is_kw(const token_t *t, const char *kw)
{
    return (t->type == TOK_WORD && !t->quoted && strcmp(t->text, kw) == 0);
}

static int is_reserved_word(const token_t *t)
{
    if (t->type != TOK_WORD || t->quoted)
        return 0;
    static const char * const kws[] = {
        "if", "then", "elif", "else", "fi",
        "for", "in", "do", "done",
        "while", "until", "case", "esac",
        "{", "}", "!", NULL
    };
    for (int i = 0; kws[i]; i++) {
        if (strcmp(t->text, kws[i]) == 0)
            return 1;
    }
    return 0;
}

static tsh_node_t *new_node(tsh_node_type_t type)
{
    tsh_node_t *n = (tsh_node_t *)calloc(1, sizeof(tsh_node_t));
    if (n) {
        n->type = type;
        n->refcount = 1;
    }
    return n;
}

tsh_node_t *parser_node_ref(tsh_node_t *node)
{
    if (node)
        node->refcount++;
    return node;
}

void parser_node_unref(tsh_node_t *node)
{
    if (!node)
        return;
    if (--node->refcount > 0)
        return;

    for (int i = 0; i < node->redir_count; i++)
        free(node->redirs[i].target);
    free(node->redirs);

    switch (node->type) {
    case NODE_CMD:
        for (int i = 0; i < node->u.cmd.assign_count; i++) {
            free(node->u.cmd.assigns[i].name);
            free(node->u.cmd.assigns[i].value);
        }
        free(node->u.cmd.assigns);
        for (int i = 0; i < node->u.cmd.word_count; i++)
            free(node->u.cmd.words[i]);
        free(node->u.cmd.words);
        break;
    case NODE_PIPELINE:
        for (int i = 0; i < node->u.pipeline.count; i++)
            parser_node_unref(node->u.pipeline.cmds[i]);
        free(node->u.pipeline.cmds);
        break;
    case NODE_LIST:
        for (int i = 0; i < node->u.list.count; i++)
            parser_node_unref(node->u.list.items[i]);
        free(node->u.list.items);
        free(node->u.list.ops);
        break;
    case NODE_SUBSHELL:
    case NODE_BRACE:
        parser_node_unref(node->u.group.body);
        break;
    case NODE_IF:
        for (int i = 0; i < node->u.if_stmt.branch_count; i++) {
            parser_node_unref(node->u.if_stmt.branches[i].cond);
            parser_node_unref(node->u.if_stmt.branches[i].body);
        }
        free(node->u.if_stmt.branches);
        parser_node_unref(node->u.if_stmt.else_body);
        break;
    case NODE_FOR:
        free(node->u.for_stmt.var_name);
        for (int i = 0; i < node->u.for_stmt.word_count; i++)
            free(node->u.for_stmt.words[i]);
        free(node->u.for_stmt.words);
        parser_node_unref(node->u.for_stmt.body);
        break;
    case NODE_LOOP:
        parser_node_unref(node->u.loop.cond);
        parser_node_unref(node->u.loop.body);
        break;
    case NODE_CASE:
        free(node->u.case_stmt.word);
        for (int i = 0; i < node->u.case_stmt.item_count; i++) {
            for (int j = 0; j < node->u.case_stmt.items[i].pattern_count; j++)
                free(node->u.case_stmt.items[i].patterns[j]);
            free(node->u.case_stmt.items[i].patterns);
            parser_node_unref(node->u.case_stmt.items[i].body);
        }
        free(node->u.case_stmt.items);
        break;
    case NODE_FUNCDEF:
        free(node->u.funcdef.name);
        parser_node_unref(node->u.funcdef.body);
        break;
    }

    free(node);
}

static int is_redir_token(tok_type_t t)
{
    return (t == TOK_IO_NUMBER || t == TOK_LT || t == TOK_GT || t == TOK_DGT ||
            t == TOK_DLT || t == TOK_DLT_DASH || t == TOK_LT_AMP ||
            t == TOK_GT_AMP || t == TOK_AMP_GT || t == TOK_AMP_DGT);
}

static int add_redir(tsh_node_t *node, tsh_redir_t r)
{
    tsh_redir_t *nr = (tsh_redir_t *)realloc(
        node->redirs, (size_t)(node->redir_count + 1) * sizeof(tsh_redir_t));
    if (!nr) {
        free(r.target);
        return -1;
    }
    node->redirs = nr;
    node->redirs[node->redir_count++] = r;
    return 0;
}

static int parse_one_redir(parser_t *p, tsh_node_t *node)
{
    int fd = -1;
    if (peek(p)->type == TOK_IO_NUMBER) {
        fd = atoi(peek(p)->text);
        advance(p);
    }

    token_t *op = peek(p);
    tsh_redir_t r;
    memset(&r, 0, sizeof(r));

    switch (op->type) {
    case TOK_LT:
        r.op = REDIR_IN;
        r.fd = (fd >= 0) ? fd : STDIN_FILENO;
        break;
    case TOK_GT:
        r.op = REDIR_OUT;
        r.fd = (fd >= 0) ? fd : STDOUT_FILENO;
        break;
    case TOK_DGT:
        r.op = REDIR_APPEND;
        r.fd = (fd >= 0) ? fd : STDOUT_FILENO;
        break;
    case TOK_LT_AMP:
        r.op = REDIR_DUP_IN;
        r.fd = (fd >= 0) ? fd : STDIN_FILENO;
        break;
    case TOK_GT_AMP:
        r.op = REDIR_DUP_OUT;
        r.fd = (fd >= 0) ? fd : STDOUT_FILENO;
        break;
    case TOK_AMP_GT:
        r.op = REDIR_OUT_BOTH;
        r.fd = STDOUT_FILENO;
        break;
    case TOK_AMP_DGT:
        r.op = REDIR_APPEND_BOTH;
        r.fd = STDOUT_FILENO;
        break;
    case TOK_DLT:
        r.op = REDIR_HEREDOC;
        r.fd = (fd >= 0) ? fd : STDIN_FILENO;
        break;
    case TOK_DLT_DASH:
        r.op = REDIR_HEREDOC_STRIP;
        r.fd = (fd >= 0) ? fd : STDIN_FILENO;
        break;
    default:
        p->err = 1;
        return -1;
    }

    advance(p);
    token_t *targ = peek(p);
    if (targ->type != TOK_WORD) {
        if (targ->type == TOK_EOF)
            p->err = 1;
        else
            p->err = 1;
        return -1;
    }

    if (r.op == REDIR_HEREDOC || r.op == REDIR_HEREDOC_STRIP) {
        int hidx = targ->heredoc_idx;
        if (hidx < 0 || hidx >= p->lx->hd_count || !p->lx->heredocs[hidx].collected) {
            p->incomplete = 1;
            return -1;
        }
        r.target = tsh_strdup(p->lx->heredocs[hidx].body);
        r.heredoc_expand = p->lx->heredocs[hidx].expand;
    } else {
        r.target = tsh_strdup(targ->text);
    }

    advance(p);
    return add_redir(node, r);
}

static void parse_trailing_redirs(parser_t *p, tsh_node_t *node)
{
    while (!p->err && !p->incomplete && is_redir_token(peek(p)->type)) {
        if (parse_one_redir(p, node) != 0)
            break;
    }
}

static int is_assignment_word(const char *s, size_t *eq_pos)
{
    if (!s || (!isalpha((unsigned char)s[0]) && s[0] != '_'))
        return 0;
    size_t i = 1;
    while (s[i] && s[i] != '=') {
        if (!isalnum((unsigned char)s[i]) && s[i] != '_')
            return 0;
        i++;
    }
    if (s[i] == '=') {
        *eq_pos = i;
        return 1;
    }
    return 0;
}

static tsh_node_t *parse_compound_list(parser_t *p, const char * const *stop_kws,
                                       int stop_rparen, int stop_dsemi);
static tsh_node_t *parse_command(parser_t *p);

static int at_stop_token(parser_t *p, const char * const *stop_kws,
                         int stop_rparen, int stop_dsemi)
{
    token_t *t = peek(p);
    if (t->type == TOK_EOF)
        return 1;
    if (stop_rparen && t->type == TOK_RPAREN)
        return 1;
    if (stop_dsemi && t->type == TOK_DSEMI)
        return 1;
    if (stop_kws && t->type == TOK_WORD && !t->quoted) {
        for (int i = 0; stop_kws[i]; i++) {
            if (strcmp(t->text, stop_kws[i]) == 0)
                return 1;
        }
    }
    return 0;
}

static tsh_node_t *parse_if(parser_t *p)
{
    advance(p); /* 'if' */
    tsh_node_t *n = new_node(NODE_IF);
    if (!n)
        return NULL;

    static const char * const then_stops[] = { "then", NULL };
    static const char * const body_stops[] = { "elif", "else", "fi", NULL };

    for (;;) {
        tsh_node_t *cond = parse_compound_list(p, then_stops, 0, 0);
        if (p->err || p->incomplete) {
            parser_node_unref(cond);
            parser_node_unref(n);
            return NULL;
        }
        if (!is_kw(peek(p), "then")) {
            parser_node_unref(cond);
            parser_node_unref(n);
            if (peek(p)->type == TOK_EOF)
                p->incomplete = 1;
            else
                p->err = 1;
            return NULL;
        }
        advance(p); /* 'then' */

        tsh_node_t *body = parse_compound_list(p, body_stops, 0, 0);
        if (p->err || p->incomplete) {
            parser_node_unref(cond);
            parser_node_unref(body);
            parser_node_unref(n);
            return NULL;
        }

        tsh_if_branch_t *nb = (tsh_if_branch_t *)realloc(
            n->u.if_stmt.branches,
            (size_t)(n->u.if_stmt.branch_count + 1) * sizeof(tsh_if_branch_t));
        if (!nb) {
            parser_node_unref(cond);
            parser_node_unref(body);
            parser_node_unref(n);
            return NULL;
        }
        n->u.if_stmt.branches = nb;
        n->u.if_stmt.branches[n->u.if_stmt.branch_count].cond = cond;
        n->u.if_stmt.branches[n->u.if_stmt.branch_count].body = body;
        n->u.if_stmt.branch_count++;

        if (is_kw(peek(p), "elif")) {
            advance(p);
            continue;
        }
        if (is_kw(peek(p), "else")) {
            advance(p);
            static const char * const fi_stops[] = { "fi", NULL };
            n->u.if_stmt.else_body = parse_compound_list(p, fi_stops, 0, 0);
            if (p->err || p->incomplete) {
                parser_node_unref(n);
                return NULL;
            }
        }
        break;
    }

    if (!is_kw(peek(p), "fi")) {
        parser_node_unref(n);
        if (peek(p)->type == TOK_EOF)
            p->incomplete = 1;
        else
            p->err = 1;
        return NULL;
    }
    advance(p); /* 'fi' */
    parse_trailing_redirs(p, n);
    return n;
}

static tsh_node_t *parse_for(parser_t *p)
{
    advance(p); /* 'for' */
    if (peek(p)->type != TOK_WORD || peek(p)->quoted || !tsh_is_valid_name(peek(p)->text)) {
        if (peek(p)->type == TOK_EOF)
            p->incomplete = 1;
        else
            p->err = 1;
        return NULL;
    }

    tsh_node_t *n = new_node(NODE_FOR);
    if (!n)
        return NULL;
    n->u.for_stmt.var_name = tsh_strdup(peek(p)->text);
    advance(p);

    skip_newlines(p);
    if (is_kw(peek(p), "in")) {
        n->u.for_stmt.has_in = 1;
        advance(p);
        while (peek(p)->type == TOK_WORD) {
            char **nw = (char **)realloc(
                n->u.for_stmt.words,
                (size_t)(n->u.for_stmt.word_count + 1) * sizeof(char *));
            if (!nw) {
                parser_node_unref(n);
                return NULL;
            }
            n->u.for_stmt.words = nw;
            n->u.for_stmt.words[n->u.for_stmt.word_count++] = tsh_strdup(peek(p)->text);
            advance(p);
        }
    }

    if (peek(p)->type == TOK_SEMI)
        advance(p);
    skip_newlines(p);

    if (!is_kw(peek(p), "do")) {
        parser_node_unref(n);
        if (peek(p)->type == TOK_EOF)
            p->incomplete = 1;
        else
            p->err = 1;
        return NULL;
    }
    advance(p); /* 'do' */

    static const char * const done_stops[] = { "done", NULL };
    n->u.for_stmt.body = parse_compound_list(p, done_stops, 0, 0);
    if (p->err || p->incomplete || !is_kw(peek(p), "done")) {
        if (!p->err && peek(p)->type == TOK_EOF)
            p->incomplete = 1;
        else if (!p->incomplete)
            p->err = 1;
        parser_node_unref(n);
        return NULL;
    }
    advance(p); /* 'done' */
    parse_trailing_redirs(p, n);
    return n;
}

static tsh_node_t *parse_loop(parser_t *p, int is_until)
{
    advance(p); /* 'while' / 'until' */
    tsh_node_t *n = new_node(NODE_LOOP);
    if (!n)
        return NULL;
    n->u.loop.is_until = is_until;

    static const char * const do_stops[] = { "do", NULL };
    n->u.loop.cond = parse_compound_list(p, do_stops, 0, 0);
    if (p->err || p->incomplete || !is_kw(peek(p), "do")) {
        if (!p->err && peek(p)->type == TOK_EOF)
            p->incomplete = 1;
        else if (!p->incomplete)
            p->err = 1;
        parser_node_unref(n);
        return NULL;
    }
    advance(p); /* 'do' */

    static const char * const done_stops[] = { "done", NULL };
    n->u.loop.body = parse_compound_list(p, done_stops, 0, 0);
    if (p->err || p->incomplete || !is_kw(peek(p), "done")) {
        if (!p->err && peek(p)->type == TOK_EOF)
            p->incomplete = 1;
        else if (!p->incomplete)
            p->err = 1;
        parser_node_unref(n);
        return NULL;
    }
    advance(p); /* 'done' */
    parse_trailing_redirs(p, n);
    return n;
}

static tsh_node_t *parse_case(parser_t *p)
{
    advance(p); /* 'case' */
    if (peek(p)->type != TOK_WORD) {
        p->err = 1;
        return NULL;
    }
    tsh_node_t *n = new_node(NODE_CASE);
    if (!n)
        return NULL;
    n->u.case_stmt.word = tsh_strdup(peek(p)->text);
    advance(p);

    skip_newlines(p);
    if (!is_kw(peek(p), "in")) {
        if (peek(p)->type == TOK_EOF)
            p->incomplete = 1;
        else
            p->err = 1;
        parser_node_unref(n);
        return NULL;
    }
    advance(p); /* 'in' */
    skip_newlines(p);

    static const char * const item_stops[] = { "esac", NULL };

    while (!is_kw(peek(p), "esac")) {
        if (peek(p)->type == TOK_EOF) {
            p->incomplete = 1;
            parser_node_unref(n);
            return NULL;
        }
        if (peek(p)->type == TOK_LPAREN)
            advance(p);

        tsh_case_item_t item;
        memset(&item, 0, sizeof(item));

        for (;;) {
            if (peek(p)->type != TOK_WORD) {
                p->err = 1;
                parser_node_unref(n);
                return NULL;
            }
            char **np = (char **)realloc(
                item.patterns, (size_t)(item.pattern_count + 1) * sizeof(char *));
            if (!np) {
                parser_node_unref(n);
                return NULL;
            }
            item.patterns = np;
            item.patterns[item.pattern_count++] = tsh_strdup(peek(p)->text);
            advance(p);
            if (peek(p)->type == TOK_PIPE) {
                advance(p);
                continue;
            }
            break;
        }

        if (peek(p)->type != TOK_RPAREN) {
            for (int j = 0; j < item.pattern_count; j++)
                free(item.patterns[j]);
            free(item.patterns);
            p->err = 1;
            parser_node_unref(n);
            return NULL;
        }
        advance(p); /* ')' */
        skip_newlines(p);

        item.body = parse_compound_list(p, item_stops, 0, 1);
        if (p->err || p->incomplete) {
            for (int j = 0; j < item.pattern_count; j++)
                free(item.patterns[j]);
            free(item.patterns);
            parser_node_unref(item.body);
            parser_node_unref(n);
            return NULL;
        }

        tsh_case_item_t *ni = (tsh_case_item_t *)realloc(
            n->u.case_stmt.items,
            (size_t)(n->u.case_stmt.item_count + 1) * sizeof(tsh_case_item_t));
        if (!ni) {
            for (int j = 0; j < item.pattern_count; j++)
                free(item.patterns[j]);
            free(item.patterns);
            parser_node_unref(item.body);
            parser_node_unref(n);
            return NULL;
        }
        n->u.case_stmt.items = ni;
        n->u.case_stmt.items[n->u.case_stmt.item_count++] = item;

        if (peek(p)->type == TOK_DSEMI) {
            advance(p);
            skip_newlines(p);
        } else {
            skip_newlines(p);
            break;
        }
    }

    if (!is_kw(peek(p), "esac")) {
        if (peek(p)->type == TOK_EOF)
            p->incomplete = 1;
        else
            p->err = 1;
        parser_node_unref(n);
        return NULL;
    }
    advance(p); /* 'esac' */
    parse_trailing_redirs(p, n);
    return n;
}

static tsh_node_t *parse_brace(parser_t *p)
{
    advance(p); /* '{' */
    static const char * const brace_stops[] = { "}", NULL };
    tsh_node_t *body = parse_compound_list(p, brace_stops, 0, 0);
    if (p->err || p->incomplete) {
        parser_node_unref(body);
        return NULL;
    }
    if (!is_kw(peek(p), "}")) {
        parser_node_unref(body);
        if (peek(p)->type == TOK_EOF)
            p->incomplete = 1;
        else
            p->err = 1;
        return NULL;
    }
    advance(p); /* '}' */
    tsh_node_t *n = new_node(NODE_BRACE);
    if (!n) {
        parser_node_unref(body);
        return NULL;
    }
    n->u.group.body = body;
    parse_trailing_redirs(p, n);
    return n;
}

static tsh_node_t *parse_subshell(parser_t *p)
{
    advance(p); /* '(' */
    tsh_node_t *body = parse_compound_list(p, NULL, 1, 0);
    if (p->err || p->incomplete) {
        parser_node_unref(body);
        return NULL;
    }
    if (peek(p)->type != TOK_RPAREN) {
        parser_node_unref(body);
        if (peek(p)->type == TOK_EOF)
            p->incomplete = 1;
        else
            p->err = 1;
        return NULL;
    }
    advance(p); /* ')' */
    tsh_node_t *n = new_node(NODE_SUBSHELL);
    if (!n) {
        parser_node_unref(body);
        return NULL;
    }
    n->u.group.body = body;
    parse_trailing_redirs(p, n);
    return n;
}

static tsh_node_t *parse_simple_cmd(parser_t *p)
{
    tsh_node_t *n = new_node(NODE_CMD);
    if (!n)
        return NULL;

    for (;;) {
        token_t *t = peek(p);
        if (is_redir_token(t->type)) {
            if (parse_one_redir(p, n) != 0) {
                parser_node_unref(n);
                return NULL;
            }
            continue;
        }
        if (t->type != TOK_WORD)
            break;

        if (n->u.cmd.word_count == 0) {
            if (is_reserved_word(t))
                break;
            size_t eq_pos = 0;
            if (is_assignment_word(t->text, &eq_pos)) {
                tsh_assign_t *na = (tsh_assign_t *)realloc(
                    n->u.cmd.assigns,
                    (size_t)(n->u.cmd.assign_count + 1) * sizeof(tsh_assign_t));
                if (!na) {
                    parser_node_unref(n);
                    return NULL;
                }
                n->u.cmd.assigns = na;
                n->u.cmd.assigns[n->u.cmd.assign_count].name = tsh_strndup(t->text, eq_pos);
                n->u.cmd.assigns[n->u.cmd.assign_count].value = tsh_strdup(t->text + eq_pos + 1);
                n->u.cmd.assign_count++;
                advance(p);
                continue;
            }
        }

        char **nw = (char **)realloc(
            n->u.cmd.words, (size_t)(n->u.cmd.word_count + 1) * sizeof(char *));
        if (!nw) {
            parser_node_unref(n);
            return NULL;
        }
        n->u.cmd.words = nw;
        n->u.cmd.words[n->u.cmd.word_count++] = tsh_strdup(t->text);
        advance(p);
    }

    if (n->u.cmd.word_count == 0 && n->u.cmd.assign_count == 0 && n->redir_count == 0) {
        parser_node_unref(n);
        p->err = 1;
        return NULL;
    }

    return n;
}

static tsh_node_t *parse_command(parser_t *p)
{
    token_t *t = peek(p);
    if (is_kw(t, "if")) return parse_if(p);
    if (is_kw(t, "for")) return parse_for(p);
    if (is_kw(t, "while")) return parse_loop(p, 0);
    if (is_kw(t, "until")) return parse_loop(p, 1);
    if (is_kw(t, "case")) return parse_case(p);
    if (is_kw(t, "{")) return parse_brace(p);
    if (t->type == TOK_LPAREN) return parse_subshell(p);

    /* POSIX function definition: name () compound_command */
    if (t->type == TOK_WORD && !t->quoted && tsh_is_valid_name(t->text) &&
        peek_at(p, 1)->type == TOK_LPAREN && peek_at(p, 2)->type == TOK_RPAREN) {
        char *fname = tsh_strdup(t->text);
        advance(p);
        advance(p);
        advance(p);
        skip_newlines(p);
        tsh_node_t *body = parse_command(p);
        if (!body) {
            free(fname);
            return NULL;
        }
        tsh_node_t *fn = new_node(NODE_FUNCDEF);
        if (!fn) {
            free(fname);
            parser_node_unref(body);
            return NULL;
        }
        fn->u.funcdef.name = fname;
        fn->u.funcdef.body = body;
        return fn;
    }

    return parse_simple_cmd(p);
}

static tsh_node_t *parse_pipeline(parser_t *p)
{
    int negate = 0;
    if (is_kw(peek(p), "!")) {
        negate = 1;
        advance(p);
    }

    tsh_node_t *first = parse_command(p);
    if (!first)
        return NULL;

    if (peek(p)->type != TOK_PIPE && !negate)
        return first;

    tsh_node_t *pl = new_node(NODE_PIPELINE);
    if (!pl) {
        parser_node_unref(first);
        return NULL;
    }
    pl->u.pipeline.negate = negate;
    pl->u.pipeline.cmds = (tsh_node_t **)calloc(1, sizeof(tsh_node_t *));
    if (!pl->u.pipeline.cmds) {
        parser_node_unref(first);
        parser_node_unref(pl);
        return NULL;
    }
    pl->u.pipeline.cmds[0] = first;
    pl->u.pipeline.count = 1;

    while (peek(p)->type == TOK_PIPE) {
        advance(p);
        skip_newlines(p);
        if (peek(p)->type == TOK_EOF) {
            p->incomplete = 1;
            parser_node_unref(pl);
            return NULL;
        }
        tsh_node_t *next = parse_command(p);
        if (!next) {
            parser_node_unref(pl);
            return NULL;
        }
        tsh_node_t **nc = (tsh_node_t **)realloc(
            pl->u.pipeline.cmds,
            (size_t)(pl->u.pipeline.count + 1) * sizeof(tsh_node_t *));
        if (!nc) {
            parser_node_unref(next);
            parser_node_unref(pl);
            return NULL;
        }
        pl->u.pipeline.cmds = nc;
        pl->u.pipeline.cmds[pl->u.pipeline.count++] = next;
    }

    return pl;
}

static tsh_node_t *parse_and_or(parser_t *p)
{
    tsh_node_t *first = parse_pipeline(p);
    if (!first)
        return NULL;

    if (peek(p)->type != TOK_AND && peek(p)->type != TOK_OR)
        return first;

    tsh_node_t *list = new_node(NODE_LIST);
    if (!list) {
        parser_node_unref(first);
        return NULL;
    }

    list->u.list.items = (tsh_node_t **)calloc(1, sizeof(tsh_node_t *));
    list->u.list.ops = (tsh_list_op_t *)calloc(1, sizeof(tsh_list_op_t));
    if (!list->u.list.items || !list->u.list.ops) {
        parser_node_unref(first);
        parser_node_unref(list);
        return NULL;
    }
    list->u.list.items[0] = first;
    list->u.list.ops[0] = LIST_SEMI;
    list->u.list.count = 1;

    while (peek(p)->type == TOK_AND || peek(p)->type == TOK_OR) {
        tsh_list_op_t op = (peek(p)->type == TOK_AND) ? LIST_AND : LIST_OR;
        advance(p);
        skip_newlines(p);
        if (peek(p)->type == TOK_EOF) {
            p->incomplete = 1;
            parser_node_unref(list);
            return NULL;
        }
        tsh_node_t *next = parse_pipeline(p);
        if (!next) {
            parser_node_unref(list);
            return NULL;
        }
        tsh_node_t **ni = (tsh_node_t **)realloc(
            list->u.list.items, (size_t)(list->u.list.count + 1) * sizeof(tsh_node_t *));
        tsh_list_op_t *no = (tsh_list_op_t *)realloc(
            list->u.list.ops, (size_t)(list->u.list.count + 1) * sizeof(tsh_list_op_t));
        if (!ni || !no) {
            free(ni ? ni : list->u.list.items);
            free(no ? no : list->u.list.ops);
            parser_node_unref(next);
            list->u.list.items = NULL;
            list->u.list.ops = NULL;
            list->u.list.count = 0;
            parser_node_unref(list);
            return NULL;
        }
        list->u.list.items = ni;
        list->u.list.ops = no;
        list->u.list.ops[list->u.list.count - 1] = op;
        list->u.list.items[list->u.list.count] = next;
        list->u.list.ops[list->u.list.count] = LIST_SEMI;
        list->u.list.count++;
    }

    return list;
}

static tsh_node_t *parse_compound_list(parser_t *p, const char * const *stop_kws,
                                       int stop_rparen, int stop_dsemi)
{
    tsh_node_t *list = new_node(NODE_LIST);
    if (!list)
        return NULL;

    for (;;) {
        skip_newlines(p);
        if (at_stop_token(p, stop_kws, stop_rparen, stop_dsemi))
            break;

        tsh_node_t *item = parse_and_or(p);
        if (!item) {
            parser_node_unref(list);
            return NULL;
        }

        tsh_list_op_t op = LIST_SEMI;
        if (peek(p)->type == TOK_AMP) {
            op = LIST_BG;
            advance(p);
        } else if (peek(p)->type == TOK_SEMI) {
            op = LIST_SEMI;
            advance(p);
        } else if (peek(p)->type == TOK_NEWLINE) {
            op = LIST_SEMI;
            advance(p);
        }

        tsh_node_t **ni = (tsh_node_t **)realloc(
            list->u.list.items, (size_t)(list->u.list.count + 1) * sizeof(tsh_node_t *));
        tsh_list_op_t *no = (tsh_list_op_t *)realloc(
            list->u.list.ops, (size_t)(list->u.list.count + 1) * sizeof(tsh_list_op_t));
        if (!ni || !no) {
            parser_node_unref(item);
            parser_node_unref(list);
            return NULL;
        }
        list->u.list.items = ni;
        list->u.list.ops = no;
        list->u.list.items[list->u.list.count] = item;
        list->u.list.ops[list->u.list.count] = op;
        list->u.list.count++;

        skip_newlines(p);
        if (at_stop_token(p, stop_kws, stop_rparen, stop_dsemi))
            break;

        if (op == LIST_SEMI &&
            peek_at(p, -1)->type != TOK_SEMI &&
            peek_at(p, -1)->type != TOK_NEWLINE &&
            peek_at(p, -1)->type != TOK_AMP) {
            /* Adjacent command without separator is a syntax error. */
            p->err = 1;
            parser_node_unref(list);
            return NULL;
        }
    }

    if (list->u.list.count == 0) {
        parser_node_unref(list);
        return NULL;
    }
    if (list->u.list.count == 1 && list->u.list.ops[0] == LIST_SEMI &&
        list->redir_count == 0) {
        tsh_node_t *single = parser_node_ref(list->u.list.items[0]);
        parser_node_unref(list);
        return single;
    }
    return list;
}

int parser_parse_program(const char *src, tsh_node_t **out, int *incomplete)
{
    if (out)
        *out = NULL;
    if (incomplete)
        *incomplete = 0;
    if (!src)
        return 0;

    lexer_t lx;
    if (tokenize(src, &lx) != 0) {
        int inc = lx.incomplete;
        lexer_free(&lx);
        if (incomplete)
            *incomplete = inc;
        return inc ? 1 : -1;
    }

    parser_t p;
    p.lx = &lx;
    p.pos = 0;
    p.incomplete = 0;
    p.err = 0;

    tsh_node_t *root = parse_compound_list(&p, NULL, 0, 0);
    if (p.incomplete) {
        parser_node_unref(root);
        lexer_free(&lx);
        if (incomplete)
            *incomplete = 1;
        return 1;
    }
    if (p.err || peek(&p)->type != TOK_EOF) {
        parser_node_unref(root);
        lexer_free(&lx);
        return -1;
    }

    lexer_free(&lx);
    if (out)
        *out = root;
    else
        parser_node_unref(root);
    return 0;
}
