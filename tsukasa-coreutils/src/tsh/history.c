/*
 * Project Tsukasa - tsh Command History Buffer Implementation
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

#include "history.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

static char g_history_entries[TSH_HISTORY_MAX][TSH_HISTORY_LINE_MAX];
static int g_history_count = 0;
static int g_history_head = 0;
static char g_history_path[512] = "";

void history_init(void)
{
    g_history_count = 0;
    g_history_head = 0;
    g_history_path[0] = '\0';
    for (int i = 0; i < TSH_HISTORY_MAX; i++)
        g_history_entries[i][0] = '\0';
}

void history_set_file(const char *path)
{
    if (!path || !path[0]) {
        g_history_path[0] = '\0';
        return;
    }
    strncpy(g_history_path, path, sizeof(g_history_path) - 1);
    g_history_path[sizeof(g_history_path) - 1] = '\0';
}

static void history_push_mem(const char *line)
{
    if (!line)
        return;

    while (*line == ' ' || *line == '\t' || *line == '\r' || *line == '\n')
        line++;
    if (*line == '\0')
        return;

    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n'))
        len--;
    if (len == 0)
        return;
    if (len >= TSH_HISTORY_LINE_MAX)
        len = TSH_HISTORY_LINE_MAX - 1;

    if (g_history_count > 0) {
        const char *prev = history_get(g_history_count - 1);
        if (prev && strlen(prev) == len && memcmp(prev, line, len) == 0)
            return;
    }

    int slot;
    if (g_history_count < TSH_HISTORY_MAX) {
        slot = (g_history_head + g_history_count) % TSH_HISTORY_MAX;
        g_history_count++;
    } else {
        slot = g_history_head;
        g_history_head = (g_history_head + 1) % TSH_HISTORY_MAX;
    }

    memcpy(g_history_entries[slot], line, len);
    g_history_entries[slot][len] = '\0';
}

void history_load(void)
{
    if (!g_history_path[0])
        return;

    int fd = open(g_history_path, O_RDONLY);
    if (fd < 0)
        return;

    char line[TSH_HISTORY_LINE_MAX];
    size_t lpos = 0;
    char buf[512];

    for (;;) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (n == 0)
            break;
        for (ssize_t i = 0; i < n; i++) {
            char c = buf[i];
            if (c == '\r')
                continue;
            if (c == '\n') {
                line[lpos] = '\0';
                if (lpos > 0)
                    history_push_mem(line);
                lpos = 0;
            } else if (lpos + 1 < sizeof(line)) {
                line[lpos++] = c;
            }
        }
    }
    if (lpos > 0) {
        line[lpos] = '\0';
        history_push_mem(line);
    }
    close(fd);
}

void history_save(void)
{
    if (!g_history_path[0])
        return;

    int fd = open(g_history_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return;

    for (int i = 0; i < g_history_count; i++) {
        const char *cmd = history_get(i);
        if (cmd && cmd[0]) {
            dprintf(fd, "%s\n", cmd);
        }
    }
    close(fd);
}

void history_add(const char *line)
{
    int prev_count = g_history_count;
    const char *prev_last = (prev_count > 0) ? history_get(prev_count - 1) : NULL;

    history_push_mem(line);

    if (g_history_path[0] && g_history_count > 0) {
        const char *cur_last = history_get(g_history_count - 1);
        if (cur_last && cur_last != prev_last) {
            int fd = open(g_history_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
            if (fd >= 0) {
                dprintf(fd, "%s\n", cur_last);
                close(fd);
            }
        }
    }
}

void history_clear(void)
{
    g_history_count = 0;
    g_history_head = 0;
    for (int i = 0; i < TSH_HISTORY_MAX; i++)
        g_history_entries[i][0] = '\0';
    if (g_history_path[0])
        history_save();
}

int history_count(void)
{
    return g_history_count;
}

const char *history_get(int index)
{
    if (index < 0 || index >= g_history_count)
        return NULL;
    int slot = (g_history_head + index) % TSH_HISTORY_MAX;
    return g_history_entries[slot];
}

int history_search_reverse(const char *query, int start_index)
{
    if (!query || !query[0] || g_history_count == 0)
        return -1;
    if (start_index >= g_history_count)
        start_index = g_history_count - 1;
    for (int i = start_index; i >= 0; i--) {
        const char *entry = history_get(i);
        if (entry && strstr(entry, query))
            return i;
    }
    return -1;
}

void history_print(int out_fd)
{
    for (int i = 0; i < g_history_count; i++) {
        const char *cmd = history_get(i);
        if (cmd)
            dprintf(out_fd, "%5d  %s\n", i + 1, cmd);
    }
}
