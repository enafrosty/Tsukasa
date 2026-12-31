/*
 * Project Tsukasa — mv Move and Rename Utility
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
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <limits.h>
#include "../coreutils_path.h"

static int g_opt_no_clobber = 0;

static const char *get_basename(const char *path)
{
    const char *last = strrchr(path, '/');
    if (last)
        return last + 1;
    return path;
}

static int move_path(const char *src, const char *dst)
{
    struct stat dst_st;
    if (g_opt_no_clobber && lstat(dst, &dst_st) == 0)
        return 0;
    if (g_opt_no_clobber && errno != ENOENT) {
        fprintf(stderr, "mv: cannot inspect destination '%s': %s\n", dst, strerror(errno));
        return 1;
    }

    if (rename(src, dst) == 0)
        return 0;
    if (errno != EXDEV) {
        fprintf(stderr, "mv: cannot move '%s' to '%s': %s\n", src, dst, strerror(errno));
        return 1;
    }

    /* Fall back to copy and delete if rename is unsupported across mounts */
    if (coreutils_copy_path("mv", src, dst, 1, 1) != 0) {
        fprintf(stderr, "mv: cannot move '%s' to '%s': %s\n", src, dst, strerror(errno));
        return 1;
    }

    return coreutils_remove_path("mv", src, 1, 0);
}

int main(int argc, char **argv)
{
    const char *operands[64];
    int op_count = 0;

    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1] != '\0') {
            for (size_t j = 1; argv[i][j]; j++) {
                if (argv[i][j] == 'f') {
                    g_opt_no_clobber = 0;
                } else if (argv[i][j] == 'n') {
                    g_opt_no_clobber = 1;
                } else {
                    fprintf(stderr, "mv: invalid option -- '%c'\n", argv[i][j]);
                    return 1;
                }
            }
            continue;
        }
        if (op_count >= 64) {
            fprintf(stderr, "mv: too many operands\n");
            return 1;
        }
        operands[op_count++] = argv[i];
    }

    if (op_count < 2) {
        fprintf(stderr, "mv: missing file operand\n");
        return 1;
    }

    const char *dest = operands[op_count - 1];
    struct stat dst_st;
    int dst_is_dir = (stat(dest, &dst_st) == 0 && S_ISDIR(dst_st.st_mode));

    if (op_count > 2 && !dst_is_dir) {
        fprintf(stderr, "mv: target '%s' is not a directory\n", dest);
        return 1;
    }

    int ret = 0;
    char target_path[PATH_MAX];

    for (int i = 0; i < op_count - 1; i++) {
        const char *src = operands[i];
        const char *final_dst = dest;

        if (dst_is_dir) {
            const char *bname = get_basename(src);
            if (coreutils_make_child_path(target_path, sizeof(target_path), dest, bname) != 0) {
                fprintf(stderr, "mv: target path too long for '%s'\n", src);
                ret = 1;
                continue;
            }
            final_dst = target_path;
        }

        if (move_path(src, final_dst) != 0)
            ret = 1;
    }

    return ret;
}
