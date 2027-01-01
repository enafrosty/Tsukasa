/*
 * Project Tsukasa — File Control Options Header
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

#ifndef _TSUKASA_FCNTL_H
#define _TSUKASA_FCNTL_H

#include <sys/types.h>

#define O_RDONLY   0x0001
#define O_WRONLY   0x0002
#define O_RDWR     (O_RDONLY | O_WRONLY)
#define O_APPEND   0x0004
#define O_CREAT    0x0008
#define O_TRUNC    0x0010
#define O_NONBLOCK  0x0020
#define O_EXCL      0x0040
#define O_NOFOLLOW  0x0080
#define O_DIRECTORY 0x0100
#define O_CLOEXEC   0x0200
#define O_PATH      0x200000

#define AT_FDCWD             (-100)
#define AT_SYMLINK_NOFOLLOW  0x100
#define AT_EMPTY_PATH        0x1000

#define F_DUPFD         0
#define F_GETFL         1
#define F_SETFL         2
#define F_GETFD         3
#define F_SETFD         4
#define F_DUPFD_CLOEXEC 1030
#define FD_CLOEXEC      1

int open(const char *pathname, int flags, ...);
int openat(int dirfd, const char *pathname, int flags, ...);
int fcntl(int fd, int cmd, ...);

#endif /* _TSUKASA_FCNTL_H */
