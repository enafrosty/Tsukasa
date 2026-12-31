/*
 * Project Tsukasa — ls Directory Listing Utility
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <limits.h>
#include <time.h>

#define COLOR_RESET   "\x1b[0m"
#define COLOR_DIR     "\x1b[1;34m"
#define COLOR_EXEC    "\x1b[1;32m"
#define COLOR_DEV     "\x1b[1;33m"

static int g_opt_all = 0;
static int g_opt_long = 0;
static int g_opt_human = 0;
static int g_opt_numeric = 0;
static int g_color = 0;

static int cmp_names(const void *a, const void *b)
{
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sa, sb);
}

static void format_mode(mode_t mode, char *out)
{
    switch (mode & S_IFMT) {
    case S_IFDIR: out[0] = 'd'; break;
    case S_IFLNK: out[0] = 'l'; break;
    case S_IFCHR: out[0] = 'c'; break;
    case S_IFBLK: out[0] = 'b'; break;
    case S_IFIFO: out[0] = 'p'; break;
    case S_IFSOCK: out[0] = 's'; break;
    default: out[0] = '-'; break;
    }
    out[1] = (mode & S_IRUSR) ? 'r' : '-';
    out[2] = (mode & S_IWUSR) ? 'w' : '-';
    out[3] = (mode & S_IXUSR) ? 'x' : '-';
    out[4] = (mode & S_IRGRP) ? 'r' : '-';
    out[5] = (mode & S_IWGRP) ? 'w' : '-';
    out[6] = (mode & S_IXGRP) ? 'x' : '-';
    out[7] = (mode & S_IROTH) ? 'r' : '-';
    out[8] = (mode & S_IWOTH) ? 'w' : '-';
    out[9] = (mode & S_IXOTH) ? 'x' : '-';
    if (mode & S_ISUID) out[3] = (mode & S_IXUSR) ? 's' : 'S';
    if (mode & S_ISGID) out[6] = (mode & S_IXGRP) ? 's' : 'S';
    if (mode & S_ISVTX) out[9] = (mode & S_IXOTH) ? 't' : 'T';
    out[10] = '\0';
}

static void format_size(off_t sz, char *out, size_t out_sz)
{
    if (!g_opt_human) {
        snprintf(out, out_sz, "%8lu", (unsigned long)sz);
        return;
    }

    if (sz < 1024) {
        snprintf(out, out_sz, "%7luB", (unsigned long)sz);
    } else if (sz < 1024 * 1024) {
        snprintf(out, out_sz, "%6luK", (unsigned long)(sz / 1024));
    } else if (sz < 1024 * 1024 * 1024) {
        snprintf(out, out_sz, "%6luM", (unsigned long)(sz / (1024 * 1024)));
    } else {
        snprintf(out, out_sz, "%6luG", (unsigned long)(sz / (1024 * 1024 * 1024)));
    }
}

static const char *get_color(mode_t mode)
{
    if (S_ISDIR(mode))
        return COLOR_DIR;
    if (S_ISCHR(mode))
        return COLOR_DEV;
    if (mode & (S_IXUSR | S_IXGRP | S_IXOTH))
        return COLOR_EXEC;
    return "";
}

static void format_id(const char *database, unsigned id, char *out, size_t cap)
{
    snprintf(out, cap, "%u", id);
    if (g_opt_numeric)
        return;

    FILE *fp = fopen(database, "r");
    if (!fp)
        return;
    char line[512];
    while (fgets(line, sizeof(line), fp)) {
        if (!strchr(line, '\n') && !feof(fp)) {
            int c;
            while ((c = fgetc(fp)) != EOF && c != '\n') {}
            continue;
        }
        if (line[0] == '#')
            continue;
        char *name_end = strchr(line, ':');
        if (!name_end || name_end == line || (size_t)(name_end - line) >= cap)
            continue;
        char *field = strchr(name_end + 1, ':');
        if (!field)
            continue;
        char *end = strchr(++field, ':');
        if (!end)
            continue;
        *end = '\0';
        if (strcmp(field, out) == 0) {
            *name_end = '\0';
            strcpy(out, line);
            break;
        }
    }
    fclose(fp);
}

static int print_entry(const char *full_path, const char *name)
{
    struct stat st;
    if (lstat(full_path, &st) != 0) {
        fprintf(stderr, "ls: cannot inspect '%s': %s\n", full_path, strerror(errno));
        return 1;
    }

    const char *color = g_color ? get_color(st.st_mode) : "";
    const char *reset = color[0] ? COLOR_RESET : "";
    if (!g_opt_long) {
        printf("%s%s%s  ", color, name, reset);
        return 0;
    }

    char mode_str[11], size_str[24], owner[64], group[64], date[32];
    struct tm tm;
    format_mode(st.st_mode, mode_str);
    format_size(st.st_size, size_str, sizeof(size_str));
    format_id("/etc/passwd", (unsigned)st.st_uid, owner, sizeof(owner));
    format_id("/etc/group", (unsigned)st.st_gid, group, sizeof(group));
    if (!localtime_r(&st.st_mtime, &tm) ||
        !strftime(date, sizeof(date), "%Y-%m-%d %H:%M", &tm))
        snprintf(date, sizeof(date), "%ld", (long)st.st_mtime);
    printf("%s %2lu %s %s %s %s %s%s%s", mode_str, (unsigned long)st.st_nlink,
           owner, group, size_str, date, color, name, reset);
    if (S_ISLNK(st.st_mode)) {
        char target[PATH_MAX + 1];
        ssize_t n = readlink(full_path, target, sizeof(target));
        if (n < 0 || (size_t)n >= sizeof(target)) {
            putchar('\n');
            fprintf(stderr, "ls: cannot read link '%s'\n", full_path);
            return 1;
        }
        target[n] = '\0';
        printf(" -> %s", target);
    }
    putchar('\n');
    return 0;
}

static int list_path(const char *path, int multi)
{
    struct stat st;
    if ((g_opt_long ? lstat(path, &st) : stat(path, &st)) != 0) {
        fprintf(stderr, "ls: cannot access '%s': %s\n", path, strerror(errno));
        return 1;
    }

    if (!S_ISDIR(st.st_mode)) {
        int rc = print_entry(path, path);
        if (!g_opt_long)
            printf("\n");
        return rc;
    }

    if (multi)
        printf("%s:\n", path);

    DIR *dir = opendir(path);
    if (!dir) {
        fprintf(stderr, "ls: cannot read directory '%s': %s\n", path, strerror(errno));
        return 1;
    }

    char **sorted = NULL;
    size_t valid = 0;
    size_t capacity = 0;
    int result = 0;
    struct dirent *entry;
    for (;;) {
        errno = 0;
        entry = readdir(dir);
        if (!entry) {
            if (errno != 0) {
                fprintf(stderr, "ls: cannot read directory '%s': %s\n", path, strerror(errno));
                result = 1;
            }
            break;
        }
        if (!g_opt_all && entry->d_name[0] == '.')
            continue;

        if (valid == capacity) {
            size_t new_capacity = capacity ? capacity * 2 : 32;
            if (new_capacity < capacity || new_capacity > (size_t)-1 / sizeof(*sorted)) {
                fprintf(stderr, "ls: too many entries in directory '%s'\n", path);
                result = 1;
                break;
            }
            char **new_sorted = realloc(sorted, new_capacity * sizeof(*sorted));
            if (!new_sorted) {
                fprintf(stderr, "ls: cannot allocate memory for directory '%s'\n", path);
                result = 1;
                break;
            }
            sorted = new_sorted;
            capacity = new_capacity;
        }

        sorted[valid] = strdup(entry->d_name);
        if (!sorted[valid]) {
            fprintf(stderr, "ls: cannot allocate memory for directory '%s'\n", path);
            result = 1;
            break;
        }
        valid++;
    }

    if (closedir(dir) != 0) {
        fprintf(stderr, "ls: cannot close directory '%s': %s\n", path, strerror(errno));
        result = 1;
    }

    if (valid > 1)
        qsort(sorted, valid, sizeof(*sorted), cmp_names);

    char full_buf[PATH_MAX];
    size_t plen = strlen(path);
    for (size_t i = 0; i < valid; i++) {
        int n = snprintf(full_buf, sizeof(full_buf), "%s%s%s", path,
                         plen && path[plen - 1] == '/' ? "" : "/", sorted[i]);
        if (n < 0 || (size_t)n >= sizeof(full_buf)) {
            fprintf(stderr, "ls: path too long below '%s'\n", path);
            result = 1;
            free(sorted[i]);
            continue;
        }
        if (print_entry(full_buf, sorted[i]) != 0)
            result = 1;
        free(sorted[i]);
    }
    free(sorted);

    if (!g_opt_long && valid > 0)
        printf("\n");

    return result;
}

int main(int argc, char **argv)
{
    const char *targets[64];
    int target_count = 0;
    g_color = isatty(STDOUT_FILENO);

    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1] != '\0') {
            for (size_t j = 1; argv[i][j]; j++) {
                if (argv[i][j] == 'a')
                    g_opt_all = 1;
                else if (argv[i][j] == 'l')
                    g_opt_long = 1;
                else if (argv[i][j] == 'n')
                    g_opt_numeric = g_opt_long = 1;
                else if (argv[i][j] == 'h')
                    g_opt_human = 1;
                else {
                    fprintf(stderr, "ls: invalid option -- '%c'\n", argv[i][j]);
                    return 2;
                }
            }
        } else {
            if (target_count < 64)
                targets[target_count++] = argv[i];
        }
    }

    if (target_count == 0) {
        targets[0] = ".";
        target_count = 1;
    }

    int ret = 0;
    for (int i = 0; i < target_count; i++) {
        if (i > 0 && target_count > 1)
            printf("\n");
        if (list_path(targets[i], target_count > 1) != 0)
            ret = 1;
    }

    return ret;
}
