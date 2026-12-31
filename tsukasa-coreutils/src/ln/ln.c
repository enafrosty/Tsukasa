/*
 * Project Tsukasa — ln Symbolic Link Utility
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

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    int i = 1;
    if (i >= argc || strcmp(argv[i], "-s") != 0) {
        fprintf(stderr, "ln: only symbolic links are supported\n");
        fprintf(stderr, "Usage: ln -s [--] TARGET LINK_OR_DIRECTORY\n");
        return 1;
    }
    i++;
    if (i < argc && strcmp(argv[i], "--") == 0)
        i++;
    else if (i < argc && argv[i][0] == '-' && argv[i][1]) {
        fprintf(stderr, "ln: unknown option '%s'\n", argv[i]);
        return 1;
    }
    if (argc - i != 2) {
        fprintf(stderr, "Usage: ln -s [--] TARGET LINK_OR_DIRECTORY\n");
        return 1;
    }

    const char *target = argv[i];
    const char *dest = argv[i + 1];
    struct stat st;
    char path[PATH_MAX];
    if (stat(dest, &st) == 0 && S_ISDIR(st.st_mode)) {
        size_t end = strlen(target);
        while (end && target[end - 1] == '/')
            end--;
        size_t start = end;
        while (start && target[start - 1] != '/')
            start--;
        size_t len = strlen(dest);
        if (start == end || len + 1 + end - start >= sizeof(path)) {
            fprintf(stderr, "ln: invalid or overlong link name\n");
            return 1;
        }
        memcpy(path, dest, len);
        if (len && path[len - 1] != '/')
            path[len++] = '/';
        memcpy(path + len, target + start, end - start);
        path[len + end - start] = '\0';
        dest = path;
    }
    if (symlink(target, dest) < 0) {
        fprintf(stderr, "ln: cannot create '%s': %s\n", dest, strerror(errno));
        return 1;
    }
    return 0;
}
