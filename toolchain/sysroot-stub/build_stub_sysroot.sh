#!/usr/bin/env bash
#
# Project Tsukasa - Populate Standalone Stub Sysroot (Headers and Libraries)
#
# Copyright (C) 2025-2026 frosty (@enafrosty) and Project Tsukasa contributors.
#
# Project Tsukasa was created and is maintained by frosty (@enafrosty).
# This program is free software: you can redistribute it and/or modify it
# under the terms of the GNU General Public License as published by the
# Free Software Foundation, either version 3 of the License, or (at your
# option) any later version. See the top-level LICENSE file.
#
# This program is distributed in the hope that it will be useful, but
# WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
#

set -euo pipefail

if [ "$#" -lt 3 ]; then
    echo "usage: $0 <cc> <ar> <sysroot-dir>" >&2
    exit 1
fi

CC="$1"
AR="$2"
SYSROOT="$3"
STUB_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

mkdir -p "${SYSROOT}/usr/include/sys" "${SYSROOT}/usr/lib" "${SYSROOT}/lib"
cp -a "${STUB_DIR}/include/." "${SYSROOT}/usr/include/"

{
    (cd "${STUB_DIR}/include" && find . -type f | sed 's|^\./|usr/include/|')
    echo "usr/lib/libc.so"
    echo "usr/lib/libc.a"
    echo "usr/lib/libm.so"
    echo "usr/lib/libm.a"
    echo "usr/lib/libpthread.a"
    echo "usr/lib/libdl.a"
    echo "usr/lib/librt.a"
    echo "usr/lib/crt1.o"
    echo "usr/lib/Scrt1.o"
    echo "usr/lib/crti.o"
    echo "usr/lib/crtn.o"
} > "${SYSROOT}/.tsukasa-stub-sysroot"

WORK_TMP="$(mktemp -d)"
trap 'rm -rf "${WORK_TMP}"' EXIT

CFLAGS=(-ffreestanding -fno-builtin -fno-stack-protector -fPIC -O2 -Wall -Wextra)

"$CC" "${CFLAGS[@]}" -I"${SYSROOT}/usr/include" -c "${STUB_DIR}/src/libc_stub.c" -o "${WORK_TMP}/libc_stub.o"
"$CC" "${CFLAGS[@]}" -I"${SYSROOT}/usr/include" -c "${STUB_DIR}/src/libm_stub.c" -o "${WORK_TMP}/libm_stub.o"

# Build shared and static libc/libm without depending on CRT or libunwind.
"$CC" -nostdlib -shared -Wl,-soname,libc.so "${WORK_TMP}/libc_stub.o" -o "${SYSROOT}/usr/lib/libc.so"
"$AR" rcs "${SYSROOT}/usr/lib/libc.a" "${WORK_TMP}/libc_stub.o"

"$CC" -nostdlib -shared -Wl,-soname,libm.so "${WORK_TMP}/libm_stub.o" -o "${SYSROOT}/usr/lib/libm.so"
"$AR" rcs "${SYSROOT}/usr/lib/libm.a" "${WORK_TMP}/libm_stub.o"

# Empty archives for -lpthread, -ldl, -lrt compatibility (symbols live in libc).
"$AR" rcs "${SYSROOT}/usr/lib/libpthread.a"
"$AR" rcs "${SYSROOT}/usr/lib/libdl.a"
"$AR" rcs "${SYSROOT}/usr/lib/librt.a"
