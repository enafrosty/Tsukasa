/*
 * Project Tsukasa — readlink Symbolic Link Target Utility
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
#include <unistd.h>

int main(int argc, char **argv)
{
    int newline = 1;
    int i = 1;
    if (i < argc && strcmp(argv[i], "-n") == 0) {
        newline = 0;
        i++;
    }
    if (i < argc && strcmp(argv[i], "--") == 0)
        i++;
    else if (i < argc && argv[i][0] == '-' && argv[i][1]) {
        fprintf(stderr, "readlink: unknown option '%s'\n", argv[i]);
        return 1;
    }
    if (argc - i != 1) {
        fprintf(stderr, "Usage: readlink [-n] [--] FILE\n");
        return 1;
    }

    char target[PATH_MAX + 1];
    ssize_t n = readlink(argv[i], target, sizeof(target));
    if (n < 0 || (size_t)n == sizeof(target)) {
        fprintf(stderr, "readlink: %s: %s\n", argv[i], strerror(n < 0 ? errno : ENAMETOOLONG));
        return 1;
    }
    if (newline)
        target[n++] = '\n';
    ssize_t offset = 0;
    while (offset < n) {
        ssize_t written = write(STDOUT_FILENO, target + offset, (size_t)(n - offset));
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0) {
            fprintf(stderr, "readlink: output failed\n");
            return 1;
        }
        offset += written;
    }
    return 0;
}
