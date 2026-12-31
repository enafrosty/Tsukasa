/*
 * Project Tsukasa — dirname Path Component Utility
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
        fprintf(stderr, "dirname: unknown option '%s'\n", argv[arg]);
        return 1;
    }

    if (argc - arg != 1) {
        fprintf(stderr, "Usage: dirname PATH\n");
        return 1;
    }

    const char *path = argv[arg];
    size_t len = strlen(path);
    while (len > 0 && path[len - 1] == '/')
        len--;

    size_t end = len;
    while (end > 0 && path[end - 1] != '/')
        end--;

    if (end == 0) {
        path = path[0] == '/' ? "/" : ".";
        end = 1;
    } else {
        while (end > 1 && path[end - 1] == '/')
            end--;
    }
    if (fwrite(path, 1, end, stdout) != end || putchar('\n') == EOF ||
        fflush(stdout) == EOF || ferror(stdout)) {
        fprintf(stderr, "dirname: output failed\n");
        return 1;
    }
    return 0;
}
