/*
 * Project Tsukasa — Recursive file operations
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

#include "../coreutils_path.h"
#include <dirent.h>
#include <fcntl.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int coreutils_make_child_path(char *out, size_t cap, const char *parent,
                                     const char *name)
{
    size_t plen = strlen(parent);
    int n;

    if (plen == 1 && parent[0] == '/')
        n = snprintf(out, cap, "/%s", name);
    else if (plen > 0 && parent[plen - 1] == '/')
        n = snprintf(out, cap, "%s%s", parent, name);
    else
        n = snprintf(out, cap, "%s/%s", parent, name);

    if (n < 0 || (size_t)n >= cap) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

/* Resolve lexical dot components, then compare each existing prefix by inode. */
static int coreutils_directory_destination_inside(const char *dst,
                                                  const struct stat *src_st)
{
    char absolute[PATH_MAX];
    char cwd[PATH_MAX];
    char normalized[PATH_MAX];
    size_t marks[PATH_MAX / 2];
    size_t depth = 0;
    size_t used = 1;
    int n;

    if (dst[0] == '/') {
        n = snprintf(absolute, sizeof(absolute), "%s", dst);
    } else {
        if (!getcwd(cwd, sizeof(cwd)))
            return -1;
        n = snprintf(absolute, sizeof(absolute), "%s/%s", cwd, dst);
    }
    if (n < 0 || (size_t)n >= sizeof(absolute)) {
        errno = ENAMETOOLONG;
        return -1;
    }

    normalized[0] = '/';
    normalized[1] = '\0';
    struct stat prefix_st;
    if (stat(normalized, &prefix_st) == 0 &&
        prefix_st.st_dev == src_st->st_dev && prefix_st.st_ino == src_st->st_ino)
        return 1;

    const char *p = absolute;
    while (*p) {
        while (*p == '/')
            p++;
        if (!*p)
            break;
        const char *start = p;
        while (*p && *p != '/')
            p++;
        size_t len = (size_t)(p - start);
        if (len == 1 && start[0] == '.')
            continue;
        if (len == 2 && start[0] == '.' && start[1] == '.') {
            if (depth > 0) {
                used = marks[--depth];
                normalized[used] = '\0';
            }
            continue;
        }
        if (depth >= sizeof(marks) / sizeof(marks[0]) ||
            used + len + (used > 1 ? 1 : 0) >= sizeof(normalized)) {
            errno = ENAMETOOLONG;
            return -1;
        }
        marks[depth++] = used;
        if (used > 1)
            normalized[used++] = '/';
        memcpy(normalized + used, start, len);
        used += len;
        normalized[used] = '\0';

        if (stat(normalized, &prefix_st) == 0 &&
            prefix_st.st_dev == src_st->st_dev && prefix_st.st_ino == src_st->st_ino)
            return 1;
    }
    return 0;
}

#define COPY_BUF_SIZE 4096

static int copy_file(const char *tool, const char *src, const char *dst)
{
    int sfd = open(src, O_RDONLY);
    if (sfd < 0) {
        fprintf(stderr, "%s: cannot open '%s': %s\n", tool, src, strerror(errno));
        return 1;
    }

    struct stat st;
    mode_t mode = 0644;
    if (fstat(sfd, &st) == 0 && st.st_mode)
        mode = st.st_mode & 0777;

    int dfd = open(dst, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, mode);
    if (dfd < 0) {
        fprintf(stderr, "%s: cannot create '%s': %s\n", tool, dst, strerror(errno));
        close(sfd);
        return 1;
    }

    char buf[COPY_BUF_SIZE];
    ssize_t n;
    int ret = 0;

    while ((n = read(sfd, buf, sizeof(buf))) > 0) {
        ssize_t written = 0;
        while (written < n) {
            ssize_t w = write(dfd, buf + written, (size_t)(n - written));
            if (w <= 0) {
                if (w == 0)
                    errno = EIO;
                fprintf(stderr, "%s: error writing to '%s': %s\n", tool, dst, strerror(errno));
                ret = 1;
                break;
            }
            written += w;
        }
        if (ret != 0)
            break;
    }

    if (n < 0) {
        fprintf(stderr, "%s: error reading '%s': %s\n", tool, src, strerror(errno));
        ret = 1;
    }

    if (close(sfd) != 0) {
        fprintf(stderr, "%s: error closing '%s': %s\n", tool, src, strerror(errno));
        ret = 1;
    }
    if (close(dfd) != 0) {
        fprintf(stderr, "%s: error closing '%s': %s\n", tool, dst, strerror(errno));
        ret = 1;
    }
    return ret;
}

static int copy_symlink(const char *tool, const char *src, const char *dst)
{
    char target[PATH_MAX];
    ssize_t len = readlink(src, target, sizeof(target) - 1);
    if (len < 0) {
        fprintf(stderr, "%s: cannot read symbolic link '%s': %s\n", tool, src, strerror(errno));
        return 1;
    }
    if ((size_t)len >= sizeof(target) - 1) {
        errno = ENAMETOOLONG;
        fprintf(stderr, "%s: symbolic link target too long: '%s'\n", tool, src);
        return 1;
    }
    target[len] = '\0';
    if (symlink(target, dst) != 0) {
        fprintf(stderr, "%s: cannot create symbolic link '%s': %s\n", tool, dst, strerror(errno));
        return 1;
    }
    return 0;
}

/* Prepend each source before descending so cleanup visits children first.
 * Never delete entries discovered only by a second walk of the source. */
typedef struct move_entry {
    struct move_entry *next;
    dev_t dev;
    ino_t ino;
    mode_t type;
    off_t size;
    time_t mtime;
    char path[];
} move_entry_t;

static int copy_path(const char *tool, const char *src, const char *dst,
                     int recursive, move_entry_t **pending);

static int copy_directory(const char *tool, const char *src, const char *dst,
                          move_entry_t **pending)
{
    struct stat src_st;
    if (lstat(src, &src_st) != 0 || !S_ISDIR(src_st.st_mode)) {
        fprintf(stderr, "%s: cannot stat directory '%s': %s\n", tool, src, strerror(errno));
        return 1;
    }

    int inside = coreutils_directory_destination_inside(dst, &src_st);
    if (inside != 0) {
        if (inside > 0)
            errno = EINVAL;
        fprintf(stderr, "%s: cannot copy directory '%s' into itself ('%s')\n", tool, src, dst);
        return 1;
    }

    if (mkdir(dst, 0755) != 0) {
        struct stat dst_st;
        if (pending || errno != EEXIST ||
            lstat(dst, &dst_st) != 0 || !S_ISDIR(dst_st.st_mode)) {
            fprintf(stderr, "%s: cannot create directory '%s': %s\n", tool, dst, strerror(errno));
            return 1;
        }
    }

    DIR *dir = opendir(src);
    if (!dir) {
        fprintf(stderr, "%s: cannot read directory '%s': %s\n", tool, src, strerror(errno));
        return 1;
    }

    int ret = 0;
    char sub_src[PATH_MAX];
    char sub_dst[PATH_MAX];
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno != 0) {
                fprintf(stderr, "%s: error reading directory '%s': %s\n", tool, src, strerror(errno));
                ret = 1;
            }
            break;
        }
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;

        if (coreutils_make_child_path(sub_src, sizeof(sub_src), src, entry->d_name) != 0 ||
            coreutils_make_child_path(sub_dst, sizeof(sub_dst), dst, entry->d_name) != 0) {
            fprintf(stderr, "%s: path too long below '%s'\n", tool, src);
            ret = 1;
            continue;
        }

        if (copy_path(tool, sub_src, sub_dst, 1, pending) != 0)
            ret = 1;
    }

    if (closedir(dir) != 0) {
        fprintf(stderr, "%s: error closing directory '%s': %s\n", tool, src, strerror(errno));
        ret = 1;
    }
    return ret;
}

static int copy_path(const char *tool, const char *src, const char *dst,
                     int recursive, move_entry_t **pending)
{
    struct stat st;
    if (lstat(src, &st) != 0) {
        fprintf(stderr, "%s: cannot stat '%s': %s\n", tool, src, strerror(errno));
        return 1;
    }

    if (pending) {
        move_entry_t *item = malloc(sizeof(*item) + strlen(src) + 1);
        if (!item) {
            fprintf(stderr, "%s: cannot track source '%s': out of memory\n", tool, src);
            return 1;
        }
        item->dev = st.st_dev;
        item->ino = st.st_ino;
        item->type = st.st_mode & S_IFMT;
        item->size = st.st_size;
        item->mtime = st.st_mtime;
        strcpy(item->path, src);
        item->next = *pending;
        *pending = item;
    }

    if (S_ISDIR(st.st_mode)) {
        if (!recursive) {
            fprintf(stderr, "%s: -r not specified; omitting directory '%s'\n", tool, src);
            return 1;
        }
        return copy_directory(tool, src, dst, pending);
    }

    if (S_ISLNK(st.st_mode))
        return copy_symlink(tool, src, dst);
    if (!S_ISREG(st.st_mode)) {
        fprintf(stderr, "%s: unsupported file type: %s\n", tool, src);
        return 1;
    }
    struct stat dst_st;
    if (lstat(dst, &dst_st) == 0 && st.st_dev == dst_st.st_dev &&
        st.st_ino == dst_st.st_ino) {
        fprintf(stderr, "%s: '%s' and '%s' are the same file\n", tool, src, dst);
        return 1;
    }
    return copy_file(tool, src, dst);
}

int coreutils_copy_path(const char *tool, const char *src, const char *dst, int recursive, int moving)
{
    move_entry_t *pending = NULL;
    int result = copy_path(tool, src, dst, recursive, moving ? &pending : NULL);
    while (pending) {
        move_entry_t *item = pending;
        pending = item->next;
        if (!result) {
            struct stat st;
            if (lstat(item->path, &st) != 0 || st.st_dev != item->dev ||
                st.st_ino != item->ino || (st.st_mode & S_IFMT) != item->type ||
                (!S_ISDIR(item->type) &&
                 (st.st_size != item->size || st.st_mtime != item->mtime))) {
                fprintf(stderr, "%s: source changed during copy: '%s'\n", tool, item->path);
                result = 1;
            } else if ((S_ISDIR(item->type) ? rmdir(item->path) : unlink(item->path)) != 0) {
                fprintf(stderr, "%s: cannot remove '%s': %s\n", tool, item->path, strerror(errno));
                result = 1;
            }
        }
        free(item);
    }
    return result;
}

int coreutils_remove_path(const char *tool, const char *path, int recursive, int force)
{
    struct stat st;
    if (lstat(path, &st) != 0) {
        if (force && errno == ENOENT)
            return 0;
        fprintf(stderr, "%s: cannot remove '%s': %s\n", tool, path, strerror(errno));
        return 1;
    }

    if (S_ISDIR(st.st_mode)) {
        if (!recursive) {
            fprintf(stderr, "%s: cannot remove '%s': Is a directory\n", tool, path);
            return 1;
        }

        /* Removing an entry can shift the remaining directory offsets. */
        for (;;) {
            DIR *dir = opendir(path);
            if (!dir) {
                fprintf(stderr, "%s: cannot read directory '%s': %s\n", tool, path, strerror(errno));
                return 1;
            }

            char name[256];
            int have_child = 0;
            int read_error = 0;
            for (;;) {
                errno = 0;
                struct dirent *entry = readdir(dir);
                if (!entry) {
                    read_error = (errno != 0);
                    break;
                }
                if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
                    continue;

                size_t len = strlen(entry->d_name);
                if (len >= sizeof(name)) {
                    errno = ENAMETOOLONG;
                    read_error = 1;
                    break;
                }
                memcpy(name, entry->d_name, len + 1);
                have_child = 1;
                break;
            }
            int close_error = closedir(dir);
            if (read_error || close_error != 0) {
                fprintf(stderr, "%s: error reading directory '%s': %s\n", tool, path, strerror(errno));
                return 1;
            }
            if (!have_child)
                break;

            char sub[PATH_MAX];
            if (coreutils_make_child_path(sub, sizeof(sub), path, name) != 0) {
                fprintf(stderr, "%s: child path too long below '%s'\n", tool, path);
                return 1;
            }
            if (coreutils_remove_path(tool, sub, 1, force) != 0)
                return 1;
        }

        if (rmdir(path) != 0) {
            fprintf(stderr, "%s: cannot remove directory '%s': %s\n", tool, path, strerror(errno));
            return 1;
        }
        return 0;
    }

    if (unlink(path) != 0) {
        fprintf(stderr, "%s: cannot remove '%s': %s\n", tool, path, strerror(errno));
        return 1;
    }
    return 0;
}
