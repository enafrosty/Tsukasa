#!/usr/bin/env bash
#
# Project Tsukasa - Build CRT Startup Objects for Sysroot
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

if [ "$#" -lt 2 ]; then
    echo "usage: $0 <cc> <sysroot-lib-dir>" >&2
    exit 1
fi

CC="$1"
OUT_LIB_DIR="$2"
CRT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

mkdir -p "$OUT_LIB_DIR"

"$CC" -nostdinc -fno-PIC -c "${CRT_DIR}/crt1.S" -o "${OUT_LIB_DIR}/crt1.o"
"$CC" -nostdinc -fPIC    -c "${CRT_DIR}/Scrt1.S" -o "${OUT_LIB_DIR}/Scrt1.o"
"$CC" -nostdinc -fPIC    -c "${CRT_DIR}/crti.S" -o "${OUT_LIB_DIR}/crti.o"
"$CC" -nostdinc -fPIC    -c "${CRT_DIR}/crtn.S" -o "${OUT_LIB_DIR}/crtn.o"
