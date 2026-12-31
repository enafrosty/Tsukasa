#!/usr/bin/env bash
#
# Project Tsukasa - Hosted x86_64-tsukasa Cross-Toolchain Builder & Packager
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

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
TOOLCHAIN_SRC="${REPO_ROOT}/toolchain"

PREFIX=""
OUTPUT_TAR="${REPO_ROOT}/tsukasa-toolchain-linux-x86_64.tar.xz"
EXT_SYSROOT=""
WORK_DIR=""
LLVM_SRC_DIR=""
SKIP_TARBALL=0
RUN_VERIFY=0
KEEP_WORK=0

usage() {
    cat <<EOF
Usage: $0 [options]

Options:
  --prefix <dir>        Target installation prefix (default: <work-dir>/stage/x86_64-tsukasa)
  --output <path>       Output tarball path (default: ./tsukasa-toolchain-linux-x86_64.tar.xz)
  --sysroot <dir>       Seed sysroot from an external sysroot (e.g. mlibc DESTDIR)
  --llvm-src <dir>      Required LLVM 19.1.7 source directory (cmake, runtimes, compiler-rt, libunwind, libcxxabi, libcxx)
  --work-dir <dir>      Persistent build directory (default: temporary)
  --skip-tarball        Do not create the .tar.xz package
  --verify              Run toolchain smoke verification after building
  --keep-work           Retain temporary files after completion
  -h, --help            Show this help message
EOF
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --prefix)
            PREFIX="$2"
            shift 2
            ;;
        --output)
            OUTPUT_TAR="$2"
            shift 2
            ;;
        --sysroot)
            EXT_SYSROOT="$2"
            shift 2
            ;;
        --llvm-src)
            LLVM_SRC_DIR="$2"
            shift 2
            ;;
        --work-dir)
            WORK_DIR="$2"
            shift 2
            ;;
        --skip-tarball)
            SKIP_TARBALL=1
            shift
            ;;
        --verify)
            RUN_VERIFY=1
            shift
            ;;
        --keep-work)
            KEEP_WORK=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "error: unknown option: $1" >&2
            usage >&2
            exit 1
            ;;
    esac
done

if [ -z "$LLVM_SRC_DIR" ] || [ ! -d "$LLVM_SRC_DIR" ]; then
    echo "error: --llvm-src must point to LLVM sources" >&2
    exit 1
fi
LLVM_SRC_DIR="$(realpath "$LLVM_SRC_DIR")"
if [ -z "$WORK_DIR" ]; then
    WORK_DIR="$(mktemp -d)"
    if [ "$KEEP_WORK" -eq 0 ]; then
        trap 'rm -rf -- "$WORK_DIR"' EXIT
    fi
elif [ "$WORK_DIR" = "/" ]; then
    echo "error: choose a dedicated build directory" >&2
    exit 1
else
    mkdir -p "$WORK_DIR"
    WORK_DIR="$(realpath "$WORK_DIR")"
fi
if [ -z "$PREFIX" ]; then
    PREFIX="${WORK_DIR}/stage/x86_64-tsukasa"
    if [ "$SKIP_TARBALL" -eq 1 ] && [ "$KEEP_WORK" -eq 0 ]; then
        trap - EXIT
    fi
fi
PREFIX="$(realpath -m "$PREFIX")"
if [ -e "$PREFIX" ] && [ -n "$(ls -A "$PREFIX")" ]; then
    echo "error: use an empty installation prefix" >&2
    exit 1
fi

find_llvm_tool() {
    local base="$1"
    local cand
    for cand in "$base" "${base}-22" "${base}-21" "${base}-20" "${base}-19" "${base}-18"; do
        if command -v "$cand" >/dev/null 2>&1; then
            command -v "$cand"
            return 0
        fi
    done
    return 1
}

HOST_CLANG="$(find_llvm_tool clang || true)"
HOST_LLD="$(find_llvm_tool ld.lld || true)"
HOST_AR="$(find_llvm_tool llvm-ar || true)"
HOST_PYTHON3="$(command -v python3 || true)"
if [ -z "$HOST_CLANG" ] || [ -z "$HOST_LLD" ] || [ -z "$HOST_AR" ] || [ -z "$HOST_PYTHON3" ]; then
    echo "error: clang, ld.lld, llvm-ar, and python3 are required on PATH" >&2
    exit 1
fi
if ! command -v ninja >/dev/null 2>&1; then
    echo "error: ninja is required on PATH" >&2
    exit 1
fi

CMAKE_BIN="$(command -v cmake || true)"
if [ -z "$CMAKE_BIN" ]; then
    echo "error: cmake is required" >&2
    exit 1
fi

for req in cmake runtimes compiler-rt libunwind libcxxabi libcxx llvm/cmake; do
    if [ ! -d "${LLVM_SRC_DIR}/${req}" ]; then
        echo "error: missing LLVM source component '${req}' in ${LLVM_SRC_DIR}" >&2
        exit 1
    fi
done

TARGET_TRIPLE="x86_64-unknown-linux-musl"
RT_LIB_DIR="${PREFIX}/lib/clang-rt/lib/${TARGET_TRIPLE}"
SYSROOT_DIR="${PREFIX}/sysroot"

echo "[*] Installing x86_64-tsukasa wrappers and configs into ${PREFIX}..."
mkdir -p "${PREFIX}/bin" "${RT_LIB_DIR}" \
         "${PREFIX}/share/cmake" "${PREFIX}/share/meson" \
         "${SYSROOT_DIR}/usr/include" "${SYSROOT_DIR}/usr/lib" "${SYSROOT_DIR}/lib"

install -m 0755 "${TOOLCHAIN_SRC}/wrappers/x86_64-tsukasa-clang" "${PREFIX}/bin/x86_64-tsukasa-clang"
ln -sf x86_64-tsukasa-clang "${PREFIX}/bin/x86_64-tsukasa-clang++"
ln -sf x86_64-tsukasa-clang "${PREFIX}/bin/x86_64-tsukasa-cc"
ln -sf x86_64-tsukasa-clang "${PREFIX}/bin/x86_64-tsukasa-c++"

install -m 0755 "${TOOLCHAIN_SRC}/wrappers/x86_64-tsukasa-ld" "${PREFIX}/bin/x86_64-tsukasa-ld"
install -m 0755 "${TOOLCHAIN_SRC}/wrappers/x86_64-tsukasa-tool" "${PREFIX}/bin/x86_64-tsukasa-tool"
for tool in ar ranlib strip objdump readelf nm objcopy; do
    ln -sf x86_64-tsukasa-tool "${PREFIX}/bin/x86_64-tsukasa-${tool}"
done

install -m 0644 "${TOOLCHAIN_SRC}/cmake/x86_64-tsukasa.cmake" "${PREFIX}/share/cmake/x86_64-tsukasa.cmake"
install -m 0644 "${TOOLCHAIN_SRC}/meson/x86_64-tsukasa.cross.in" "${PREFIX}/share/meson/x86_64-tsukasa.cross.in"

if [ -n "$EXT_SYSROOT" ]; then
    echo "[*] Seeding sysroot from ${EXT_SYSROOT}..."
    cp -a "${EXT_SYSROOT}/." "${SYSROOT_DIR}/"
else
    echo "[*] Building standalone stub sysroot and CRT objects..."
    bash "${TOOLCHAIN_SRC}/sysroot-stub/build_stub_sysroot.sh" \
        "${PREFIX}/bin/x86_64-tsukasa-clang" \
        "${PREFIX}/bin/x86_64-tsukasa-ar" \
        "${SYSROOT_DIR}"
    bash "${TOOLCHAIN_SRC}/crt/build_crt.sh" \
        "${PREFIX}/bin/x86_64-tsukasa-clang" \
        "${SYSROOT_DIR}/usr/lib"
fi
TC_CC="${PREFIX}/bin/x86_64-tsukasa-clang"
TC_CXX="${PREFIX}/bin/x86_64-tsukasa-clang++"
TC_AR="${PREFIX}/bin/x86_64-tsukasa-ar"
TC_RANLIB="${PREFIX}/bin/x86_64-tsukasa-ranlib"

echo "[*] Building compiler-rt builtins..."
CRT_BUILD="${WORK_DIR}/build-compiler-rt"
mkdir -p "$CRT_BUILD" "$RT_LIB_DIR"
"$CMAKE_BIN" -G Ninja \
    -S "${LLVM_SRC_DIR}/compiler-rt/lib/builtins" \
    -B "$CRT_BUILD" \
    -DCMAKE_SYSTEM_NAME=Linux \
    -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
    -DPython3_EXECUTABLE="$HOST_PYTHON3" \
    -DCMAKE_C_COMPILER="$TC_CC" \
    -DCMAKE_ASM_COMPILER="$TC_CC" \
    -DCMAKE_AR="$TC_AR" \
    -DCMAKE_RANLIB="$TC_RANLIB" \
    -DCMAKE_C_COMPILER_TARGET="$TARGET_TRIPLE" \
    -DCMAKE_ASM_COMPILER_TARGET="$TARGET_TRIPLE" \
    -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
    -DCMAKE_C_FLAGS="-fPIC -O2 -fno-stack-protector" \
    -DCOMPILER_RT_BUILD_BUILTINS=ON \
    -DCOMPILER_RT_BUILD_CRT=OFF \
    -DCOMPILER_RT_DEFAULT_TARGET_ONLY=ON \
    -DCOMPILER_RT_BAREMETAL_BUILD=ON \
    -DLLVM_RUNTIMES_BUILD=ON \
    -DLLVM_ENABLE_PER_TARGET_RUNTIME_DIR=OFF

ninja -C "$CRT_BUILD" -j"${JOBS:-4}"
BUILTINS_A="$(find "$CRT_BUILD" -name 'libclang_rt.builtins*.a' | head -n 1)"
if [ -z "$BUILTINS_A" ] || [ ! -f "$BUILTINS_A" ]; then
    echo "error: failed to locate built libclang_rt.builtins archive" >&2
    exit 1
fi
cp "$BUILTINS_A" "${RT_LIB_DIR}/libclang_rt.builtins.a"
cp "$BUILTINS_A" "${RT_LIB_DIR}/libclang_rt.builtins-x86_64.a"

echo "[*] Building compiler-rt CRT objects (crtbegin/crtend)..."
CRT_SRC="${LLVM_SRC_DIR}/compiler-rt/lib/builtins"
CRT_COMMON_FLAGS=(-std=c11 -O2 -DCRT_HAS_INITFINI_ARRAY -DEH_USE_FRAME_REGISTRY -Wno-pedantic -fno-stack-protector)
"$TC_CC" "${CRT_COMMON_FLAGS[@]}" -fno-PIC -c "${CRT_SRC}/crtbegin.c" -o "${RT_LIB_DIR}/crtbegin.o"
"$TC_CC" "${CRT_COMMON_FLAGS[@]}" -fPIC    -c "${CRT_SRC}/crtbegin.c" -o "${RT_LIB_DIR}/crtbeginS.o"
cp "${RT_LIB_DIR}/crtbeginS.o" "${RT_LIB_DIR}/crtbeginT.o"
"$TC_CC" "${CRT_COMMON_FLAGS[@]}" -fno-PIC -c "${CRT_SRC}/crtend.c" -o "${RT_LIB_DIR}/crtend.o"
"$TC_CC" "${CRT_COMMON_FLAGS[@]}" -fPIC    -c "${CRT_SRC}/crtend.c" -o "${RT_LIB_DIR}/crtendS.o"

echo "[*] Building libunwind, libc++abi, and libc++ via LLVM runtimes..."
RT_BUILD="${WORK_DIR}/build-runtimes"
# Bootstrap runtimes load at process startup. Only a full loader can resolve dynamic TLS.
RT_TLS=""
RT_CXX_FLAGS=""
RT_OPTIONS=()
if [ -f "${SYSROOT_DIR}/.tsukasa-stub-sysroot" ]; then
    RT_TLS="-ftls-model=initial-exec"
elif [ -f "${SYSROOT_DIR}/usr/include/mlibc-config.h" ]; then
    # mlibc 6.3 has clock_gettime but omits the feature macro checked by
    # libc++ 19. Its nl_types.h and locale API lack message catalog support.
    echo "[*] Building libc++ for mlibc without localization"
    RT_CXX_FLAGS="-D_POSIX_TIMERS=200809L"
    RT_OPTIONS+=(-DLIBCXX_ENABLE_LOCALIZATION=OFF)
fi
mkdir -p "$RT_BUILD"
"$CMAKE_BIN" -G Ninja \
    -S "${LLVM_SRC_DIR}/runtimes" \
    -B "$RT_BUILD" \
    -DLLVM_ENABLE_RUNTIMES="libunwind;libcxxabi;libcxx" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_SYSTEM_NAME=Linux \
    -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
    -DPython3_EXECUTABLE="$HOST_PYTHON3" \
    -DCMAKE_C_COMPILER="$TC_CC" \
    -DCMAKE_CXX_COMPILER="$TC_CXX" \
    -DCMAKE_ASM_COMPILER="$TC_CC" \
    -DCMAKE_AR="$TC_AR" \
    -DCMAKE_RANLIB="$TC_RANLIB" \
    -DCMAKE_C_COMPILER_WORKS=1 \
    -DCMAKE_CXX_COMPILER_WORKS=1 \
    -DCMAKE_ASM_COMPILER_WORKS=1 \
    -DCMAKE_SIZEOF_VOID_P=8 \
    -DCMAKE_INSTALL_PREFIX="${SYSROOT_DIR}/usr" \
    -DCMAKE_INSTALL_LIBDIR=lib \
    -DCMAKE_C_FLAGS="-fPIC -O2 -DELAST=4095 ${RT_TLS}" \
    -DCMAKE_CXX_FLAGS="-fPIC -O2 -DELAST=4095 ${RT_TLS} ${RT_CXX_FLAGS}" \
    -DLLVM_INCLUDE_TESTS=OFF \
    -DLLVM_INCLUDE_DOCS=OFF \
    -DLIBUNWIND_USE_COMPILER_RT=ON \
    -DLIBUNWIND_ENABLE_SHARED=ON \
    -DLIBUNWIND_ENABLE_STATIC=ON \
    -DLIBUNWIND_ENABLE_THREADS=ON \
    -DLIBUNWIND_INCLUDE_DOCS=OFF \
    -DLIBUNWIND_INCLUDE_TESTS=OFF \
    -DLIBCXXABI_USE_LLVM_UNWINDER=ON \
    -DLIBCXXABI_USE_COMPILER_RT=ON \
    -DLIBCXXABI_ENABLE_SHARED=ON \
    -DLIBCXXABI_ENABLE_STATIC=ON \
    -DLIBCXXABI_HAS_PTHREAD_API=ON \
    -DLIBCXXABI_INCLUDE_TESTS=OFF \
    -DLIBCXX_USE_COMPILER_RT=ON \
    -DLIBCXX_CXX_ABI=libcxxabi \
    -DLIBCXX_HAS_PTHREAD_API=ON \
    -DLIBCXX_EXTRA_SITE_DEFINES="_LIBCPP_PROVIDES_DEFAULT_RUNE_TABLE" \
    -DLIBCXX_ENABLE_SHARED=ON \
    -DLIBCXX_ENABLE_STATIC=ON \
    -DLIBCXX_ENABLE_ABI_LINKER_SCRIPT=ON \
    -DLIBCXX_STATICALLY_LINK_ABI_IN_STATIC_LIBRARY=ON \
    -DLIBCXX_STATICALLY_LINK_ABI_IN_SHARED_LIBRARY=OFF \
    -DLIBCXX_ENABLE_TIME_ZONE_DATABASE=OFF \
    -DLIBCXX_INCLUDE_BENCHMARKS=OFF \
    "${RT_OPTIONS[@]}" \
    -DLIBCXX_INCLUDE_TESTS=OFF

ninja -C "$RT_BUILD" -j"${JOBS:-4}"
ninja -C "$RT_BUILD" -j"${JOBS:-4}" install

if [ "$RUN_VERIFY" -eq 1 ]; then
    echo "[*] Verifying toolchain in ${PREFIX}..."
    bash "${TOOLCHAIN_SRC}/tests/verify_toolchain.sh" "$PREFIX"
fi

if [ "$SKIP_TARBALL" -eq 0 ]; then
    echo "[*] Packaging relocatable tarball: ${OUTPUT_TAR}..."
    mkdir -p "$(dirname "$(readlink -f "$OUTPUT_TAR" 2>/dev/null || echo "$OUTPUT_TAR")")"
    tar -C "$PREFIX" --transform='flags=r;s,^\.,x86_64-tsukasa,' -cf - . | xz -T2 -6 > "$OUTPUT_TAR"
    ls -lh "$OUTPUT_TAR"
fi
echo "[OK] Toolchain build complete"
