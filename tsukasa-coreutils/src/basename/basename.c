/*
 * Project Tsukasa — basename Path Component Utility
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

int main(int argc, char **argv)
{
    int arg = 1;
    if (arg < argc && strcmp(argv[arg], "--") == 0)
        arg++;
    else if (arg < argc && argv[arg][0] == '-' && argv[arg][1] != '\0') {
        fprintf(stderr, "basename: unknown option '%s'\n", argv[arg]);
        return 1;
    }

    if (argc - arg < 1 || argc - arg > 2) {
        fprintf(stderr, "Usage: basename NAME [SUFFIX]\n");
        return 1;
    }

    const char *name = argv[arg];
    size_t len = strlen(name);
    while (len > 0 && name[len - 1] == '/')
        len--;

    size_t start = len;
    while (start > 0 && name[start - 1] != '/')
        start--;

    const char *base = name + start;
    size_t base_len = len - start;
    if (base_len == 0 && name[0] == '/') {
        base = "/";
        base_len = 1;
    }

    if (argc - arg == 2) {
        const char *suffix = argv[arg + 1];
        size_t suffix_len = strlen(suffix);
        if (suffix_len > 0 && suffix_len < base_len &&
            memcmp(base + base_len - suffix_len, suffix, suffix_len) == 0)
            base_len -= suffix_len;
    }

    if (fwrite(base, 1, base_len, stdout) != base_len || putchar('\n') == EOF ||
        fflush(stdout) == EOF || ferror(stdout)) {
        fprintf(stderr, "basename: output failed\n");
        return 1;
    }
    return 0;
}
