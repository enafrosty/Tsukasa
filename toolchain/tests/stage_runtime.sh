#!/usr/bin/env bash
#
# Project Tsukasa - Stage dynamic guest probes and their runtime dependencies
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

prefix="$(realpath "$1")"
dest="$(realpath "$2")"
lib="$prefix/sysroot/usr/lib"
cc="$prefix/bin/x86_64-tsukasa-clang"
tests="$(dirname "$0")"

if [ -e "$prefix/sysroot/.tsukasa-stub-sysroot" ] || [ ! -s "$lib/ld.so" ]; then
    echo "The hosted tests require an external libc and loader" >&2
    exit 1
fi
for name in ld.so libc.so libm.so libdl.so libpthread.so librt.so \
            libc++.so.1 libc++abi.so.1 libunwind.so.1; do
    cp -L "$lib/$name" "$dest/usr/lib/$name"
done
"$cc" -std=c17 -fPIC -shared -Wl,-soname,libfoo.so "$tests/foo.c" -o "$dest/usr/lib/libfoo.so"
"$cc" -std=c17 -fPIE -pie "$tests/smoke_pie.c" -L"$dest/usr/lib" -lfoo -o "$dest/bin/HSTPIE.ELF"
"$cc" -std=c17 "$tests/smoke_c.c" -o "$dest/bin/HSTC.ELF"
"$cc"++ -std=c++20 "$tests/smoke_cxx.cpp" -o "$dest/bin/HSTCXX.ELF"
"$cc" -std=gnu17 -pthread "$tests/runtime.c" -o "$dest/bin/HSTLIB.ELF"
"$cc"++ -std=c++20 -pthread "$tests/runtime_threads.cpp" -o "$dest/bin/HSTTHR.ELF"
