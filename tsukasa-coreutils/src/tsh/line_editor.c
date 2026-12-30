/*
 * Project Tsukasa - tsh Interactive Line Editor Implementation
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

#include "line_editor.h"
#include "history.h"
#include "builtins.h"
#include "vars.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <termios.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/poll.h>

void line_editor_init(void)
{
}

static ssize_t read_byte_raw(int fd, char *out)
{
    for (;;) {
        ssize_t n = read(fd, out, 1);
        if (n < 0 && errno == EINTR)
            continue;
        return n;
    }
}

static void write_all(int fd, const void *buf, size_t len)
{
    const char *p = (const char *)buf;
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, p + off, len - off);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (w == 0)
            break;
        off += (size_t)w;
    }
}

static size_t utf8_prev(const char *buf, size_t pos)
{
    if (pos == 0)
        return 0;
    size_t i = pos - 1;
    while (i > 0 && ((unsigned char)buf[i] & 0xC0u) == 0x80u)
        i--;
    return i;
}

static size_t utf8_next(const char *buf, size_t len, size_t pos)
{
    if (pos >= len)
        return len;
    size_t i = pos + 1;
    while (i < len && ((unsigned char)buf[i] & 0xC0u) == 0x80u)
        i++;
    return i;
}

static size_t utf8_cols(const char *buf, size_t len)
{
    size_t cols = 0;
    for (size_t i = 0; i < len; i++) {
        if (((unsigned char)buf[i] & 0xC0u) != 0x80u)
            cols++;
    }
    return cols;
}

static void redraw_line(const char *prompt, const char *buf, size_t len, size_t cursor)
{
    write_all(STDOUT_FILENO, "\r", 1);
    if (prompt)
        write_all(STDOUT_FILENO, prompt, strlen(prompt));
    if (len > 0)
        write_all(STDOUT_FILENO, buf, len);
    write_all(STDOUT_FILENO, "\x1b[K", 3);
    size_t back_cols = utf8_cols(buf + cursor, len - cursor);
    for (size_t i = 0; i < back_cols; i++)
        write_all(STDOUT_FILENO, "\b", 1);
}

/* ---- Tab Completion ---- */

static int cmp_cstr(const void *a, const void *b)
{
    const char * const *sa = (const char * const *)a;
    const char * const *sb = (const char * const *)b;
    return strcmp(*sa, *sb);
}

static void vec_add_unique(tsh_strvec_t *v, const char *s)
{
    for (int i = 0; i < v->count; i++) {
        if (strcmp(v->items[i], s) == 0)
            return;
    }
    tsh_strvec_push(v, s);
}

static int is_command_position(const char *buf, size_t tok_start)
{
    size_t i = tok_start;
    while (i > 0 && (buf[i - 1] == ' ' || buf[i - 1] == '\t'))
        i--;
    if (i == 0)
        return 1;
    char prev = buf[i - 1];
    return (prev == ';' || prev == '|' || prev == '&' || prev == '(' || prev == '\n');
}

static void collect_cmd_completions(tsh_state_t *sh, const char *prefix, tsh_strvec_t *out)
{
    size_t plen = strlen(prefix);
    const char * const *builtins = builtin_names();
    for (int i = 0; builtins[i]; i++) {
        if (strncmp(builtins[i], prefix, plen) == 0)
            vec_add_unique(out, builtins[i]);
    }
    if (sh) {
        for (int i = 0; i < sh->alias_count; i++) {
            if (strncmp(sh->aliases[i].name, prefix, plen) == 0)
                vec_add_unique(out, sh->aliases[i].name);
        }
        for (int i = 0; i < sh->func_count; i++) {
            if (strncmp(sh->funcs[i].name, prefix, plen) == 0)
                vec_add_unique(out, sh->funcs[i].name);
        }
    }

    const char *path_env = sh ? var_get(sh, "PATH") : "/bin:/usr/bin:/sbin";
    if (!path_env || !path_env[0])
        path_env = "/bin:/usr/bin:/sbin";
    char *pcopy = tsh_strdup(path_env);
    if (!pcopy)
        return;

    char *tok = pcopy;
    while (tok) {
        char *colon = strchr(tok, ':');
        if (colon)
            *colon = '\0';
        const char *dir = tok[0] ? tok : ".";
        DIR *d = opendir(dir);
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                if (de->d_name[0] == '.' && prefix[0] != '.')
                    continue;
                if (strncmp(de->d_name, prefix, plen) == 0)
                    vec_add_unique(out, de->d_name);
            }
            closedir(d);
        }
        if (colon)
            tok = colon + 1;
        else
            break;
    }
    free(pcopy);
}

static void collect_path_completions(tsh_state_t *sh, const char *prefix, tsh_strvec_t *out)
{
    char *expanded_dir = NULL;
    const char *slash = strrchr(prefix, '/');
    char *dir_part = NULL;
    const char *base_part = prefix;

    if (slash) {
        size_t dlen = (size_t)(slash - prefix + 1);
        dir_part = tsh_strndup(prefix, dlen);
        base_part = slash + 1;
    } else {
        dir_part = tsh_strdup("");
    }

    const char *open_dir = dir_part[0] ? dir_part : ".";
    if (dir_part[0] == '~' && (dir_part[1] == '/' || dir_part[1] == '\0')) {
        const char *home = sh ? var_get(sh, "HOME") : "/";
        if (!home || !home[0]) home = "/";
        size_t hl = strlen(home);
        size_t rl = strlen(dir_part + 1);
        expanded_dir = (char *)malloc(hl + rl + 2);
        if (expanded_dir) {
            memcpy(expanded_dir, home, hl);
            memcpy(expanded_dir + hl, dir_part + 1, rl + 1);
            open_dir = expanded_dir;
        }
    }

    DIR *d = opendir(open_dir);
    if (d) {
        size_t blen = strlen(base_part);
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (de->d_name[0] == '.' && base_part[0] != '.')
                continue;
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
                if (base_part[0] != '.')
                    continue;
            }
            if (strncmp(de->d_name, base_part, blen) != 0)
                continue;

            tsh_sbuf_t full_cand;
            tsh_sbuf_init(&full_cand);
            tsh_sbuf_push_str(&full_cand, dir_part);
            tsh_sbuf_push_str(&full_cand, de->d_name);

            tsh_sbuf_t stat_path;
            tsh_sbuf_init(&stat_path);
            if (open_dir[0] && strcmp(open_dir, ".") != 0) {
                tsh_sbuf_push_str(&stat_path, open_dir);
                if (open_dir[strlen(open_dir) - 1] != '/')
                    tsh_sbuf_push_char(&stat_path, '/');
            }
            tsh_sbuf_push_str(&stat_path, de->d_name);

            struct stat st;
            char *spath = tsh_sbuf_take(&stat_path);
            if (stat(spath, &st) == 0 && S_ISDIR(st.st_mode))
                tsh_sbuf_push_char(&full_cand, '/');
            free(spath);

            vec_add_unique(out, tsh_sbuf_take(&full_cand));
            tsh_sbuf_free(&full_cand);
        }
        closedir(d);
    }

    free(expanded_dir);
    free(dir_part);
}

static void handle_tab_completion(tsh_state_t *sh, const char *prompt,
                                  char *buf, size_t *len, size_t *cursor,
                                  size_t max_len, int raw_mode, int tab_repeat)
{
    size_t tok_start = *cursor;
    while (tok_start > 0 && buf[tok_start - 1] != ' ' &&
           buf[tok_start - 1] != '\t' && buf[tok_start - 1] != ';' &&
           buf[tok_start - 1] != '|' && buf[tok_start - 1] != '&') {
        tok_start--;
    }

    size_t plen = *cursor - tok_start;
    char *prefix = tsh_strndup(buf + tok_start, plen);
    if (!prefix)
        return;

    tsh_strvec_t matches;
    tsh_strvec_init(&matches);

    if (is_command_position(buf, tok_start) && !strchr(prefix, '/'))
        collect_cmd_completions(sh, prefix, &matches);
    else
        collect_path_completions(sh, prefix, &matches);

    if (matches.count == 0) {
        free(prefix);
        tsh_strvec_free(&matches);
        return;
    }

    if (matches.count > 1)
        qsort(matches.items, (size_t)matches.count, sizeof(char *), cmp_cstr);

    /* Compute longest common prefix among matches */
    size_t lcp = strlen(matches.items[0]);
    for (int i = 1; i < matches.count; i++) {
        size_t k = 0;
        while (k < lcp && matches.items[i][k] == matches.items[0][k])
            k++;
        lcp = k;
    }

    if (matches.count == 1 || lcp > plen) {
        size_t add_space = (matches.count == 1 &&
                            matches.items[0][lcp - 1] != '/') ? 1 : 0;
        size_t new_tok_len = lcp + add_space;
        if (*len - plen + new_tok_len < max_len) {
            size_t tail_len = *len - *cursor;
            memmove(buf + tok_start + new_tok_len, buf + *cursor, tail_len + 1);
            memcpy(buf + tok_start, matches.items[0], lcp);
            if (add_space)
                buf[tok_start + lcp] = ' ';
            *len = *len - plen + new_tok_len;
            *cursor = tok_start + new_tok_len;
            redraw_line(prompt, buf, *len, *cursor);
        }
    } else if (tab_repeat) {
        const char *nl = raw_mode ? "\r\n" : "\n";
        write_all(STDOUT_FILENO, nl, strlen(nl));
        for (int i = 0; i < matches.count; i++) {
            write_all(STDOUT_FILENO, matches.items[i], strlen(matches.items[i]));
            write_all(STDOUT_FILENO, (i + 1 < matches.count) ? "  " : nl,
                      (i + 1 < matches.count) ? 2 : strlen(nl));
        }
        redraw_line(prompt, buf, *len, *cursor);
    }

    free(prefix);
    tsh_strvec_free(&matches);
}

/* ---- Ctrl+R Incremental Reverse Search ---- */

static int run_reverse_search(const char *prompt, char *buf, size_t *len,
                              size_t *cursor, size_t max_len, int raw_mode)
{
    char query[256];
    size_t qlen = 0;
    query[0] = '\0';

    int match_idx = history_count() - 1;
    char saved[TSH_HISTORY_LINE_MAX];
    strncpy(saved, buf, sizeof(saved) - 1);
    saved[sizeof(saved) - 1] = '\0';

    for (;;) {
        const char *match = (match_idx >= 0) ? history_get(match_idx) : "";
        if (!match)
            match = "";

        char sprompt[320];
        snprintf(sprompt, sizeof(sprompt), "(reverse-i-search)`%s': ", query);
        redraw_line(sprompt, match, strlen(match), strlen(match));

        char c = 0;
        if (read_byte_raw(STDIN_FILENO, &c) <= 0)
            return -1;

        if (c == '\r' || c == '\n') {
            size_t mlen = strlen(match);
            if (mlen >= max_len)
                mlen = max_len - 1;
            memcpy(buf, match, mlen);
            buf[mlen] = '\0';
            *len = mlen;
            *cursor = mlen;
            redraw_line(prompt, buf, *len, *cursor);
            write_all(STDOUT_FILENO, raw_mode ? "\r\n" : "\n", raw_mode ? 2 : 1);
            return 1; /* Accept and submit line */
        }

        if (c == 3 || c == 7 || c == 27) {
            /* Cancel reverse search and restore original draft */
            strncpy(buf, saved, max_len - 1);
            buf[max_len - 1] = '\0';
            *len = strlen(buf);
            *cursor = *len;
            redraw_line(prompt, buf, *len, *cursor);
            return 0;
        }

        if (c == 18) {
            /* Ctrl+R again: search older match */
            int next = history_search_reverse(query, match_idx - 1);
            if (next >= 0)
                match_idx = next;
            continue;
        }

        if (c == '\b' || c == 127) {
            if (qlen > 0) {
                query[--qlen] = '\0';
                match_idx = qlen ? history_search_reverse(query, history_count() - 1)
                                 : (history_count() - 1);
            }
            continue;
        }

        if ((unsigned char)c >= 32 && (unsigned char)c != 127) {
            if (qlen + 1 < sizeof(query)) {
                query[qlen++] = c;
                query[qlen] = '\0';
                int next = history_search_reverse(query, match_idx);
                if (next < 0)
                    next = history_search_reverse(query, history_count() - 1);
                if (next >= 0)
                    match_idx = next;
            }
            continue;
        }

        /* Any other control char exits search with current match in buffer */
        size_t mlen = strlen(match);
        if (mlen >= max_len)
            mlen = max_len - 1;
        memcpy(buf, match, mlen);
        buf[mlen] = '\0';
        *len = mlen;
        *cursor = mlen;
        redraw_line(prompt, buf, *len, *cursor);
        return 0;
    }
}

int line_editor_readline_state(tsh_state_t *sh, const char *prompt, char *buf, size_t max_len)
{
    if (!buf || max_len == 0)
        return -1;

    struct termios saved_tio;
    int raw_mode = 0;
    if (isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &saved_tio) == 0) {
        struct termios raw = saved_tio;
        cfmakeraw(&raw);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0)
            raw_mode = 1;
    }

    size_t len = 0;
    size_t cursor = 0;
    int hist_index = history_count();
    char saved_draft[TSH_HISTORY_LINE_MAX];
    int has_draft = 0;
    int last_was_tab = 0;

    saved_draft[0] = '\0';
    buf[0] = '\0';

    if (prompt)
        write_all(STDOUT_FILENO, prompt, strlen(prompt));

    for (;;) {
        char c = 0;
        ssize_t n = read_byte_raw(STDIN_FILENO, &c);
        if (n <= 0) {
            if (raw_mode)
                tcsetattr(STDIN_FILENO, TCSADRAIN, &saved_tio);
            if (len == 0)
                return -1;
            buf[len] = '\0';
            return (int)len;
        }

        if (c != '\t')
            last_was_tab = 0;

        if (c == '\r' || c == '\n') {
            buf[len] = '\0';
            write_all(STDOUT_FILENO, raw_mode ? "\r\n" : "\n", raw_mode ? 2 : 1);
            if (raw_mode)
                tcsetattr(STDIN_FILENO, TCSADRAIN, &saved_tio);
            return (int)len;
        }

        if (c == 3) {
            /* Ctrl+C: cancel current line */
            write_all(STDOUT_FILENO, raw_mode ? "^C\r\n" : "^C\n", raw_mode ? 4 : 3);
            buf[0] = '\0';
            if (raw_mode)
                tcsetattr(STDIN_FILENO, TCSADRAIN, &saved_tio);
            return 0;
        }

        if (c == 4) {
            /* Ctrl+D: EOF on empty line, forward delete otherwise */
            if (len == 0) {
                if (raw_mode)
                    tcsetattr(STDIN_FILENO, TCSADRAIN, &saved_tio);
                return -1;
            }
            if (cursor < len) {
                size_t next = utf8_next(buf, len, cursor);
                size_t d = next - cursor;
                memmove(&buf[cursor], &buf[next], len - next + 1);
                len -= d;
                redraw_line(prompt, buf, len, cursor);
            }
            continue;
        }

        if (c == 1) {
            /* Ctrl+A: Home */
            if (cursor > 0) {
                cursor = 0;
                redraw_line(prompt, buf, len, cursor);
            }
            continue;
        }

        if (c == 5) {
            /* Ctrl+E: End */
            if (cursor < len) {
                cursor = len;
                redraw_line(prompt, buf, len, cursor);
            }
            continue;
        }

        if (c == 11) {
            /* Ctrl+K: kill to end of line */
            if (cursor < len) {
                len = cursor;
                buf[len] = '\0';
                redraw_line(prompt, buf, len, cursor);
            }
            continue;
        }

        if (c == 21) {
            /* Ctrl+U: kill to start of line */
            if (cursor > 0) {
                memmove(buf, buf + cursor, len - cursor + 1);
                len -= cursor;
                cursor = 0;
                redraw_line(prompt, buf, len, cursor);
            }
            continue;
        }

        if (c == 23) {
            /* Ctrl+W: kill previous word */
            if (cursor > 0) {
                size_t old = cursor;
                while (cursor > 0 && (buf[cursor - 1] == ' ' || buf[cursor - 1] == '\t'))
                    cursor--;
                while (cursor > 0 && buf[cursor - 1] != ' ' && buf[cursor - 1] != '\t')
                    cursor--;
                memmove(buf + cursor, buf + old, len - old + 1);
                len -= (old - cursor);
                redraw_line(prompt, buf, len, cursor);
            }
            continue;
        }

        if (c == 12) {
            /* Ctrl+L: clear screen and redraw */
            write_all(STDOUT_FILENO, "\x1b[2J\x1b[H", 7);
            redraw_line(prompt, buf, len, cursor);
            continue;
        }

        if (c == 18) {
            /* Ctrl+R: incremental reverse history search */
            int sr = run_reverse_search(prompt, buf, &len, &cursor, max_len, raw_mode);
            if (sr < 0) {
                if (raw_mode)
                    tcsetattr(STDIN_FILENO, TCSADRAIN, &saved_tio);
                return -1;
            }
            if (sr == 1) {
                if (raw_mode)
                    tcsetattr(STDIN_FILENO, TCSADRAIN, &saved_tio);
                return (int)len;
            }
            continue;
        }

        if (c == '\t') {
            handle_tab_completion(sh, prompt, buf, &len, &cursor,
                                  max_len, raw_mode, last_was_tab);
            last_was_tab = 1;
            continue;
        }

        if (c == '\b' || c == 127) {
            if (cursor > 0) {
                size_t prev = utf8_prev(buf, cursor);
                size_t d = cursor - prev;
                if (cursor == len && d == 1) {
                    cursor--;
                    len--;
                    buf[len] = '\0';
                    write_all(STDOUT_FILENO, "\b \b", 3);
                } else {
                    memmove(&buf[prev], &buf[cursor], len - cursor + 1);
                    cursor = prev;
                    len -= d;
                    redraw_line(prompt, buf, len, cursor);
                }
            }
            continue;
        }

        if (c == 27) {
            if (raw_mode) {
                struct pollfd pfd = { .fd = STDIN_FILENO, .events = POLLIN, .revents = 0 };
                if (poll(&pfd, 1, 50) <= 0)
                    continue;
            }

            char s0 = 0;
            if (read_byte_raw(STDIN_FILENO, &s0) <= 0)
                continue;

            if (s0 == '[') {
                char s1 = 0;
                if (read_byte_raw(STDIN_FILENO, &s1) <= 0)
                    continue;

                if (s1 == 'A') {
                    if (hist_index > 0) {
                        if (hist_index == history_count()) {
                            size_t dlen = len < sizeof(saved_draft) - 1 ? len : sizeof(saved_draft) - 1;
                            memcpy(saved_draft, buf, dlen);
                            saved_draft[dlen] = '\0';
                            has_draft = 1;
                        }
                        hist_index--;
                        const char *h = history_get(hist_index);
                        if (h) {
                            len = strlen(h);
                            if (len >= max_len)
                                len = max_len - 1;
                            memcpy(buf, h, len);
                            buf[len] = '\0';
                            cursor = len;
                            redraw_line(prompt, buf, len, cursor);
                        }
                    }
                } else if (s1 == 'B') {
                    if (hist_index < history_count()) {
                        hist_index++;
                        if (hist_index == history_count()) {
                            if (has_draft) {
                                len = strlen(saved_draft);
                                if (len >= max_len)
                                    len = max_len - 1;
                                memcpy(buf, saved_draft, len);
                                buf[len] = '\0';
                            } else {
                                len = 0;
                                buf[0] = '\0';
                            }
                        } else {
                            const char *h = history_get(hist_index);
                            if (h) {
                                len = strlen(h);
                                if (len >= max_len)
                                    len = max_len - 1;
                                memcpy(buf, h, len);
                                buf[len] = '\0';
                            }
                        }
                        cursor = len;
                        redraw_line(prompt, buf, len, cursor);
                    }
                } else if (s1 == 'C') {
                    if (cursor < len) {
                        cursor = utf8_next(buf, len, cursor);
                        write_all(STDOUT_FILENO, "\x1b[C", 3);
                    }
                } else if (s1 == 'D') {
                    if (cursor > 0) {
                        cursor = utf8_prev(buf, cursor);
                        write_all(STDOUT_FILENO, "\x1b[D", 3);
                    }
                } else if (s1 == 'H') {
                    cursor = 0;
                    redraw_line(prompt, buf, len, cursor);
                } else if (s1 == 'F') {
                    cursor = len;
                    redraw_line(prompt, buf, len, cursor);
                } else if (s1 >= '0' && s1 <= '9') {
                    char seq[8];
                    size_t si = 0;
                    seq[si++] = s1;
                    while (si + 1 < sizeof(seq)) {
                        char ch2 = 0;
                        if (read_byte_raw(STDIN_FILENO, &ch2) <= 0)
                            break;
                        seq[si++] = ch2;
                        if (ch2 == '~' || (ch2 >= 'A' && ch2 <= 'Z'))
                            break;
                    }
                    seq[si] = '\0';
                    if (strcmp(seq, "1~") == 0 || strcmp(seq, "7~") == 0) {
                        cursor = 0;
                        redraw_line(prompt, buf, len, cursor);
                    } else if (strcmp(seq, "4~") == 0 || strcmp(seq, "8~") == 0) {
                        cursor = len;
                        redraw_line(prompt, buf, len, cursor);
                    } else if (strcmp(seq, "3~") == 0) {
                        if (cursor < len) {
                            size_t next = utf8_next(buf, len, cursor);
                            size_t d = next - cursor;
                            memmove(&buf[cursor], &buf[next], len - next + 1);
                            len -= d;
                            redraw_line(prompt, buf, len, cursor);
                        }
                    } else if (strcmp(seq, "1;5C") == 0) {
                        while (cursor < len && buf[cursor] == ' ') cursor++;
                        while (cursor < len && buf[cursor] != ' ') cursor++;
                        redraw_line(prompt, buf, len, cursor);
                    } else if (strcmp(seq, "1;5D") == 0) {
                        while (cursor > 0 && buf[cursor - 1] == ' ') cursor--;
                        while (cursor > 0 && buf[cursor - 1] != ' ') cursor--;
                        redraw_line(prompt, buf, len, cursor);
                    }
                }
            } else if (s0 == 'O') {
                char s1 = 0;
                if (read_byte_raw(STDIN_FILENO, &s1) > 0) {
                    if (s1 == 'H') {
                        cursor = 0;
                        redraw_line(prompt, buf, len, cursor);
                    } else if (s1 == 'F') {
                        cursor = len;
                        redraw_line(prompt, buf, len, cursor);
                    }
                }
            }
            continue;
        }

        /* Printable ASCII and UTF-8 bytes (>= 0x80) */
        unsigned char uc = (unsigned char)c;
        if ((uc >= 32 && uc != 127) || uc >= 0x80) {
            size_t need = 1;
            char utf[4];
            utf[0] = c;
            if ((uc & 0xE0u) == 0xC0u) need = 2;
            else if ((uc & 0xF0u) == 0xE0u) need = 3;
            else if ((uc & 0xF8u) == 0xF0u) need = 4;

            for (size_t u = 1; u < need; u++) {
                if (read_byte_raw(STDIN_FILENO, &utf[u]) <= 0) {
                    need = u;
                    break;
                }
            }

            if (len + need < max_len) {
                if (cursor == len) {
                    memcpy(buf + len, utf, need);
                    len += need;
                    buf[len] = '\0';
                    cursor = len;
                    write_all(STDOUT_FILENO, utf, need);
                } else {
                    memmove(buf + cursor + need, buf + cursor, len - cursor + 1);
                    memcpy(buf + cursor, utf, need);
                    len += need;
                    cursor += need;
                    redraw_line(prompt, buf, len, cursor);
                }
            }
        }
    }
}

int line_editor_readline(const char *prompt, char *buf, size_t max_len)
{
    return line_editor_readline_state(g_tsh, prompt, buf, max_len);
}
