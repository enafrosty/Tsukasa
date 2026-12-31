/*
 * Project Tsukasa — chmod Octal File Modes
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
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

int main(int argc, char **argv)
{
    int i = argc > 1 && strcmp(argv[1], "--") == 0 ? 2 : 1;
    if (argc - i < 2 || !argv[i][0]) {
        fprintf(stderr, "Usage: chmod [--] OCTAL_MODE FILE...\n");
        return 1;
    }

    mode_t mode = 0;
    for (const char *p = argv[i]; *p; p++) {
        if (*p < '0' || *p > '7' || mode > 0777) {
            fprintf(stderr, "chmod: invalid octal mode '%s'\n", argv[i]);
            return 1;
        }
        mode = mode * 8 + (mode_t)(*p - '0');
    }

    int result = 0;
    while (++i < argc) {
        struct stat st;
        if (chmod(argv[i], mode) != 0 || stat(argv[i], &st) != 0) {
            fprintf(stderr, "chmod: %s: %s\n", argv[i], strerror(errno));
            result = 1;
        } else if ((st.st_mode & 07777) != mode) {
            fprintf(stderr, "chmod: %s: mode change was not applied\n", argv[i]);
            result = 1;
        }
    }
    return result;
}
