/*
 * Project Tsukasa — Minimal ELF64 user-process loader (SPEC-C01 option A foundation)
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

#ifndef TSUKASA_ELF64_H
#define TSUKASA_ELF64_H

#include "../include/syscall_frame.h"

/* Spawn a ring-3 process from an ELF64 executable at the given VFS path. */
int elf64_spawn(const char *path, const char *name);

/* Same, with a spawn cmdline tokenized into argv[]. */
int elf64_spawn_cmdline(const char *path, const char *args, const char *name);

/* Finish descriptor and terminal setup before calling process_wake_blocked. */
struct process;
struct process *elf64_spawn_paused(const char *path, const char *args, const char *name);

/* Replace current process image with executable or shebang script at path. */
int elf64_execve_current(const char *path,
                         char *const argv[],
                         char *const envp[],
                         syscall_frame_t *frame);

#endif
