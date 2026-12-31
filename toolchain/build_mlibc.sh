#!/usr/bin/env bash
#
# Project Tsukasa - External mlibc sysroot builder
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

if [ "$#" -ne 3 ]; then
    echo "usage: $0 <mlibc-source> <linux-uapi-headers> <new-sysroot>" >&2
    exit 2
fi

src="$(realpath "$1")"
uapi="$(realpath "$2")"
dest="$(realpath -m "$3")"
for file in "$src/ci/linux-x86_64-clang.cross-file" "$src/meson.build" \
            "$uapi/asm/unistd.h" "$uapi/asm-generic/unistd.h" "$uapi/linux/types.h"; do
    if [ ! -f "$file" ]; then
        echo "error: missing $file" >&2
        exit 1
    fi
done
if [ -e "$dest" ] || [ -L "$dest" ]; then
    echo "error: sysroot must be a new directory" >&2
    exit 1
fi

work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT

# Use the upstream Linux syscall backend for ABI testing. Keep build tools
# and any subproject metadata writes away from the caller's source tree.
cp -a "$src" "$work/source"
mkdir "$work/uapi"
cp -a "$uapi"/{asm,asm-generic,linux} "$work/uapi/"
meson setup --wrap-mode=nodownload \
    --cross-file "$work/source/ci/linux-x86_64-clang.cross-file" \
    --prefix=/usr --libdir=lib -Dlinux_kernel_headers="$work/uapi" \
    -Ddefault_library=both -Dposix_option=enabled -Duse_freestnd_hdrs=enabled \
    -Dbuildtype=release "$work/build" "$work/source"
ninja -C "$work/build" -j"${JOBS:-4}"
DESTDIR="$work/root" meson install -C "$work/build" --no-rebuild
cp -a "$work/uapi/." "$work/root/usr/include/"
mkdir -p "$work/root/lib"
ln -s ../usr/lib/ld.so "$work/root/lib/ld.so"
for name in ld.so libc.so libc.a libm.so crt1.o Scrt1.o crti.o crtn.o; do
    test -s "$work/root/usr/lib/$name" || { echo "error: missing $name" >&2; exit 1; }
done
mkdir "$dest"
cp -a "$work/root/." "$dest/"
echo "[OK] Installed external mlibc sysroot at $dest"
