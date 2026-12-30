/*
 * Project Tsukasa - C Runtime Startup (PIE / Shared-Aware Executable)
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

.text
.global _start
.type _start, @function
.extern main
.extern _init
.extern _fini
.extern __libc_start_main

_start:
    xor %rbp, %rbp
    mov (%rsp), %rsi
    lea 8(%rsp), %rdx
    and $-16, %rsp
    mov main@GOTPCREL(%rip), %rdi
    lea _init(%rip), %rcx
    lea _fini(%rip), %r8
    xor %r9d, %r9d
    push %rax
    push %rdx
    call __libc_start_main@PLT
    ud2
.size _start, . - _start
