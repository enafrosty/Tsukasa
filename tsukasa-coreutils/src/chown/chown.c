/*
 * Project Tsukasa — chown Numeric File Ownership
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

static int parse_id(const char *start, const char *end)
{
    int value = 0;
    if (start == end)
        return -1;
    for (const char *p = start; p < end; p++) {
        if (*p < '0' || *p > '9' || value > (INT_MAX - (*p - '0')) / 10)
            return -1;
        value = value * 10 + (*p - '0');
    }
    return value;
}

int main(int argc, char **argv)
{
    int i = argc > 1 && strcmp(argv[1], "--") == 0 ? 2 : 1;
    if (argc - i < 2) {
        fprintf(stderr, "Usage: chown [--] UID[:GID] FILE...\n");
        return 1;
    }
    const char *spec = argv[i];
    const char *colon = strchr(spec, ':');
    const char *end = spec + strlen(spec);
    uid_t owner = parse_id(spec, colon ? colon : end);
    gid_t group = colon ? parse_id(colon + 1, end) : -1;
    if (owner < 0 || (colon && group < 0)) {
        fprintf(stderr, "chown: invalid numeric owner '%s'\n", spec);
        return 1;
    }

    int result = 0;
    while (++i < argc) {
        struct stat st;
        /* The ext4 backend writes both fields even for an owner-only change. */
        if (!colon && stat(argv[i], &st) != 0) {
            fprintf(stderr, "chown: %s: %s\n", argv[i], strerror(errno));
            result = 1;
            continue;
        }
        gid_t desired_group = colon ? group : st.st_gid;
        if (chown(argv[i], owner, desired_group) != 0 || stat(argv[i], &st) != 0) {
            fprintf(stderr, "chown: %s: %s\n", argv[i], strerror(errno));
            result = 1;
        } else if (st.st_uid != owner || st.st_gid != desired_group) {
            fprintf(stderr, "chown: %s: ownership change was not applied\n", argv[i]);
            result = 1;
        }
    }
    return result;
}
