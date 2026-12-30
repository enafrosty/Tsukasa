#!/usr/bin/env bash
#
# Project Tsukasa - Relocated Cross-Toolchain Verification & ELF Inspection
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

if [ "$#" -lt 1 ]; then
    echo "usage: $0 <relocated-toolchain-prefix>" >&2
    exit 1
fi

TC_PREFIX="$(cd "$1" && pwd)"
TEST_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT_DIR="$(mktemp -d)"
trap 'rm -rf "$OUT_DIR"' EXIT

CC="${TC_PREFIX}/bin/x86_64-tsukasa-clang"
CXX="${TC_PREFIX}/bin/x86_64-tsukasa-clang++"
READELF="${TC_PREFIX}/bin/x86_64-tsukasa-readelf"
OBJDUMP="${TC_PREFIX}/bin/x86_64-tsukasa-objdump"
NM="${TC_PREFIX}/bin/x86_64-tsukasa-nm"
AR="${TC_PREFIX}/bin/x86_64-tsukasa-ar"
STRIP="${TC_PREFIX}/bin/x86_64-tsukasa-strip"

echo "[1/6] Checking driver wrappers and target macros..."
[ "$("$CC" -dumpmachine)" = "x86_64-tsukasa" ] || { echo "FAIL: -dumpmachine mismatch"; exit 1; }
SYSROOT_PRINTED="$("$CC" -print-sysroot)"
case "$SYSROOT_PRINTED" in
    "${TC_PREFIX}/sysroot"*) ;;
    *) echo "FAIL: unexpected -print-sysroot: $SYSROOT_PRINTED"; exit 1 ;;
esac

MACROS="$("$CC" -dM -E -x c /dev/null)"
grep -q '^#define __TSUKASA__ 1$' <<< "$MACROS" || { echo "FAIL: missing __TSUKASA__"; exit 1; }
grep -q '^#define __unix__ 1$' <<< "$MACROS" || { echo "FAIL: missing __unix__"; exit 1; }
if grep -q '__linux__' <<< "$MACROS"; then
    echo "FAIL: __linux__ leaked into target macros"
    exit 1
fi

echo "[2/6] Checking for host header/library leakage..."
"$CC" -H -std=c11 -c "${TEST_DIR}/smoke_c.c" -o "${OUT_DIR}/smoke_c.o" 2> "${OUT_DIR}/c_headers.log"
"$CXX" -H -std=c++17 -c "${TEST_DIR}/smoke_cxx.cpp" -o "${OUT_DIR}/smoke_cxx.o" 2> "${OUT_DIR}/cxx_headers.log"
for trace in "${OUT_DIR}"/*_headers.log; do
    while read -r depth path; do
        [[ "$depth" =~ ^\.+$ ]] || continue
        case "$path" in
            "${TC_PREFIX}/sysroot/"*|*/lib/clang/*/include/*|*/lib64/clang/*/include/*) ;;
            *) echo "FAIL: unexpected system header in $trace ($path)"; exit 1 ;;
        esac
    done < "$trace"
done

echo "[3/6] Compiling & inspecting hosted C17 executable..."
"$CC" -std=c17 -Wall -Wextra -Werror "${TEST_DIR}/smoke_c.c" -o "${OUT_DIR}/smoke_c"
"$READELF" -h -l -d -S "${OUT_DIR}/smoke_c" > "${OUT_DIR}/smoke_c.elf.txt"
grep -Eq 'Type:[[:space:]]+DYN[[:space:]]' "${OUT_DIR}/smoke_c.elf.txt" || { echo "FAIL: smoke_c is not ET_DYN"; exit 1; }
grep -q '/usr/lib/ld.so' "${OUT_DIR}/smoke_c.elf.txt" || { echo "FAIL: smoke_c missing PT_INTERP /usr/lib/ld.so"; exit 1; }
grep -q '\.init_array' "${OUT_DIR}/smoke_c.elf.txt" || { echo "FAIL: smoke_c missing .init_array"; exit 1; }
if "$NM" -u "${OUT_DIR}/smoke_c" | grep 'GLIBC_' >/dev/null; then
    echo "FAIL: host GLIBC symbols leaked into smoke_c"
    exit 1
fi

echo "[4/6] Compiling & inspecting hosted C++20 executable (vector, string, exceptions)..."
"$CXX" -std=c++20 -Wall -Wextra -Werror "${TEST_DIR}/smoke_cxx.cpp" -o "${OUT_DIR}/smoke_cxx"
"$READELF" -h -l -d -S "${OUT_DIR}/smoke_cxx" > "${OUT_DIR}/smoke_cxx.elf.txt"
grep -Eq 'Type:[[:space:]]+DYN[[:space:]]' "${OUT_DIR}/smoke_cxx.elf.txt" || { echo "FAIL: smoke_cxx is not ET_DYN"; exit 1; }
grep -q '/usr/lib/ld.so' "${OUT_DIR}/smoke_cxx.elf.txt" || { echo "FAIL: smoke_cxx missing PT_INTERP /usr/lib/ld.so"; exit 1; }
grep -q '\.init_array' "${OUT_DIR}/smoke_cxx.elf.txt" || { echo "FAIL: smoke_cxx missing .init_array"; exit 1; }
grep -q '\.eh_frame' "${OUT_DIR}/smoke_cxx.elf.txt" || { echo "FAIL: smoke_cxx missing .eh_frame"; exit 1; }
grep -q 'libc++.so' "${OUT_DIR}/smoke_cxx.elf.txt" || { echo "FAIL: smoke_cxx missing DT_NEEDED libc++.so"; exit 1; }
if "$NM" -u "${OUT_DIR}/smoke_cxx" | grep -E 'GLIBC_|GLIBCXX_' >/dev/null; then
    echo "FAIL: host GLIBC/GLIBCXX symbols leaked into smoke_cxx"
    exit 1
fi
"$NM" "${OUT_DIR}/smoke_cxx" | grep '__cxa_throw' >/dev/null || { echo "FAIL: missing __cxa_throw reference"; exit 1; }

echo "[5/6] Compiling & inspecting shared library libfoo.so (-shared -fPIC)..."
"$CC" -std=c17 -Wall -Wextra -Werror -shared -fPIC -Wl,-soname,libfoo.so \
    "${TEST_DIR}/foo.c" -o "${OUT_DIR}/libfoo.so"
"$READELF" -h -l -d -S "${OUT_DIR}/libfoo.so" > "${OUT_DIR}/libfoo.elf.txt"
grep -Eq 'Type:[[:space:]]+DYN[[:space:]]' "${OUT_DIR}/libfoo.elf.txt" || { echo "FAIL: libfoo.so is not ET_DYN"; exit 1; }
if grep -q 'INTERP' "${OUT_DIR}/libfoo.elf.txt"; then
    echo "FAIL: shared library libfoo.so must not have PT_INTERP"
    exit 1
fi
grep -q '\.init_array' "${OUT_DIR}/libfoo.elf.txt" || { echo "FAIL: libfoo.so missing .init_array"; exit 1; }
"$OBJDUMP" -d "${OUT_DIR}/libfoo.so" | grep 'foo_add' >/dev/null || { echo "FAIL: libfoo.so missing foo_add disassembly"; exit 1; }

echo "[6/6] Compiling & inspecting PIE executable linked against libfoo.so (-fPIE -pie)..."
"$CC" -std=c17 -Wall -Wextra -Werror -fPIE -pie \
    "${TEST_DIR}/smoke_pie.c" -L"${OUT_DIR}" -lfoo -o "${OUT_DIR}/smoke_pie"
"$READELF" -h -l -d -S "${OUT_DIR}/smoke_pie" > "${OUT_DIR}/smoke_pie.elf.txt"
grep -Eq 'Type:[[:space:]]+DYN[[:space:]]' "${OUT_DIR}/smoke_pie.elf.txt" || { echo "FAIL: smoke_pie is not ET_DYN"; exit 1; }
grep -q '/usr/lib/ld.so' "${OUT_DIR}/smoke_pie.elf.txt" || { echo "FAIL: smoke_pie missing PT_INTERP /usr/lib/ld.so"; exit 1; }
grep -q 'libfoo.so' "${OUT_DIR}/smoke_pie.elf.txt" || { echo "FAIL: smoke_pie missing DT_NEEDED libfoo.so"; exit 1; }
grep -q 'libc.so' "${OUT_DIR}/smoke_pie.elf.txt" || { echo "FAIL: smoke_pie missing DT_NEEDED libc.so"; exit 1; }
grep -q '\.init_array' "${OUT_DIR}/smoke_pie.elf.txt" || { echo "FAIL: smoke_pie missing .init_array"; exit 1; }
"$OBJDUMP" -d "${OUT_DIR}/smoke_pie" | grep 'foo_add' >/dev/null || { echo "FAIL: smoke_pie disassembly missing foo_add PLT call"; exit 1; }

for exe in smoke_c smoke_cxx smoke_pie; do
    grep -Eq 'FLAGS_1.*PIE' "${OUT_DIR}/${exe}.elf.txt" || {
        echo "FAIL: $exe missing PIE flag"
        exit 1
    }
done
for elf in "${OUT_DIR}"/*.elf.txt; do
    grep -Eq 'Class:.*ELF64' "$elf" && grep -Eq 'Machine:.*X86-64' "$elf" || {
        echo "FAIL: unexpected ELF target in $elf"
        exit 1
    }
done

# Verify ar/ranlib/strip wrappers work cleanly.
"$CC" -c "${TEST_DIR}/foo.c" -o "${OUT_DIR}/foo.o"
"$AR" rcs "${OUT_DIR}/libfoo.a" "${OUT_DIR}/foo.o"
"${TC_PREFIX}/bin/x86_64-tsukasa-ranlib" "${OUT_DIR}/libfoo.a"
cp "${OUT_DIR}/smoke_pie" "${OUT_DIR}/smoke_pie.stripped"
"$STRIP" "${OUT_DIR}/smoke_pie.stripped"

echo "[OK] All x86_64-tsukasa relocated toolchain checks passed."
