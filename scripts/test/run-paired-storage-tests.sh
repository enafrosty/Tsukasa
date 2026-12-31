#!/usr/bin/env bash
#
# Project Tsukasa - Paired ext4 and FAT32 Guest Regression Test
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
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
ISO="${1:-${REPO_ROOT}/tsukasa.iso}"
TIMEOUT_SECONDS="${TSUKASA_PAIRED_TEST_TIMEOUT:-180}"

usage() {
    cat <<EOF
Usage: $0 [path/to/tsukasa.iso]
Build disposable paired ext4/FAT32 images, run the in-guest storage regression,
then verify both images with host fsck. Defaults to the repository tsukasa.iso.
Set TSUKASA_PAIRED_TEST_TIMEOUT to change the QEMU timeout (default: 180s).
EOF
}

if [ "$#" -eq 1 ] && { [ "$1" = "-h" ] || [ "$1" = "--help" ]; }; then
    usage >&2
    exit 0
fi
if [ "$#" -gt 1 ]; then
    usage >&2
    exit 2
fi
if [ ! -f "$ISO" ]; then
    echo "ERROR: ISO image not found: $ISO" >&2
    usage >&2
    exit 2
fi
if ! [[ "$TIMEOUT_SECONDS" =~ ^[1-9][0-9]*$ ]]; then
    echo "ERROR: TSUKASA_PAIRED_TEST_TIMEOUT must be a positive integer" >&2
    exit 2
fi

require_tool() {
    if ! command -v "$1" >/dev/null 2>&1; then
        echo "ERROR: required host tool not found: $1" >&2
        exit 2
    fi
}

for tool in mkfs.ext4 mkfs.fat mcopy mmd python3 qemu-system-x86_64 timeout e2fsck fsck.fat; do
    require_tool "$tool"
done

WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/tsukasa-paired-storage.XXXXXX")"
EXT4_IMG="${WORK_DIR}/ext4.img"
FAT32_IMG="${WORK_DIR}/fat32.img"
SERIAL_LOG="${WORK_DIR}/qemu.log"
SERIAL_CLEAN="${WORK_DIR}/qemu.clean.log"
EXT4_FSCK_LOG="${WORK_DIR}/e2fsck.log"
FAT32_FSCK_LOG="${WORK_DIR}/fsck.fat.log"
KEEP_WORK=0

cleanup() {
    if [ "$KEEP_WORK" -eq 1 ]; then
        echo "[paired-storage] evidence retained at ${WORK_DIR}" >&2
    else
        rm -rf "$WORK_DIR"
    fi
}
trap cleanup EXIT

echo "[paired-storage] creating 64 MiB ext4 and FAT32 fixtures in ${WORK_DIR}"
mkdir -p \
    "${WORK_DIR}/ext4-root/a/b/c" \
    "${WORK_DIR}/fat-files/dir1/dir2"

python3 - "${WORK_DIR}/pattern.bin" <<'PY'
import sys

path = sys.argv[1]
size = 11 * 1024 * 1024
with open(path, "wb") as output:
    for base in range(0, size, 65536):
        end = min(base + 65536, size)
        output.write(bytes(
            (((off >> 12) * 37 + (off & 0xFF) * 13 + 0x5A) & 0xFF)
            for off in range(base, end)
        ))
PY

cp "${WORK_DIR}/pattern.bin" "${WORK_DIR}/ext4-root/big.bin"
cp "${WORK_DIR}/pattern.bin" "${WORK_DIR}/fat-files/BIGFILE.BIN"
printf 'hello from nested ext4\n' > "${WORK_DIR}/ext4-root/a/b/c/hello.txt"
ln -s a/b/c/hello.txt "${WORK_DIR}/ext4-root/link_hello"
printf 'hello from nested fat32\n' > "${WORK_DIR}/fat-files/dir1/dir2/nested.txt"
printf 'mixed case LFN payload\n' > "${WORK_DIR}/fat-files/Long Mixed Case File.txt"

truncate -s 64M "$EXT4_IMG" "$FAT32_IMG"
# lwext4 does not support the metadata_csum_seed incompatible feature.
mkfs.ext4 -F -b 4096 -O ^metadata_csum_seed -d "${WORK_DIR}/ext4-root" "$EXT4_IMG"
mkfs.fat -F 32 "$FAT32_IMG"
mmd -i "$FAT32_IMG" ::/dir1
mmd -i "$FAT32_IMG" ::/dir1/dir2
mcopy -i "$FAT32_IMG" "${WORK_DIR}/fat-files/BIGFILE.BIN" ::/BIGFILE.BIN
mcopy -i "$FAT32_IMG" "${WORK_DIR}/fat-files/dir1/dir2/nested.txt" ::/dir1/dir2/nested.txt
mcopy -i "$FAT32_IMG" "${WORK_DIR}/fat-files/Long Mixed Case File.txt" "::/Long Mixed Case File.txt"

echo "[paired-storage] booting guest test runner with VirtIO disks vda=ext4, vdb=FAT32"
set +e
timeout --foreground --signal=TERM --kill-after=10s "${TIMEOUT_SECONDS}s" \
    qemu-system-x86_64 \
        -cdrom "$ISO" \
        -drive "file=${EXT4_IMG},if=virtio,format=raw" \
        -drive "file=${FAT32_IMG},if=virtio,format=raw" \
        -m 256 \
        -smp 2 \
        -vga std \
        -display none \
        -no-reboot \
        -serial stdio \
        -fw_cfg name=opt/org.tsukasa.test,string=1 \
        > "$SERIAL_LOG" 2>&1
QEMU_RC=$?
set -e
tr -d '\r' < "$SERIAL_LOG" > "$SERIAL_CLEAN"

if [ "$QEMU_RC" -ne 0 ]; then
    KEEP_WORK=1
    if [ "$QEMU_RC" -eq 124 ]; then
        echo "ERROR: QEMU timed out after ${TIMEOUT_SECONDS}s" >&2
    else
        echo "ERROR: QEMU exited with status ${QEMU_RC}" >&2
    fi
    tail -n 80 "$SERIAL_CLEAN" >&2 || true
    exit 1
fi

if grep -a -E '^\[TEST\] .* FAIL([ :]|$)' "$SERIAL_CLEAN"; then
    KEEP_WORK=1
    echo "ERROR: guest test log contains failures" >&2
    exit 1
fi
if ! grep -a -F -x -q '[TEST] ext4_fat32_images PASS' "$SERIAL_CLEAN"; then
    KEEP_WORK=1
    echo "ERROR: paired ext4/FAT32 test did not pass" >&2
    tail -n 80 "$SERIAL_CLEAN" >&2 || true
    exit 1
fi
if ! grep -a -F -x -q '[TEST] ALL DONE' "$SERIAL_CLEAN"; then
    KEEP_WORK=1
    echo "ERROR: guest runner did not reach ALL DONE" >&2
    tail -n 80 "$SERIAL_CLEAN" >&2 || true
    exit 1
fi

grep -a -E "^\[TEST\] .* PASS$" "$SERIAL_CLEAN"

echo "[paired-storage] checking ext4 image"
if ! e2fsck -fn "$EXT4_IMG" > "$EXT4_FSCK_LOG" 2>&1; then
    KEEP_WORK=1
    cat "$EXT4_FSCK_LOG" >&2
    echo "ERROR: e2fsck reported ext4 errors" >&2
    exit 1
fi
echo "[paired-storage] checking FAT32 image"
if ! fsck.fat -n "$FAT32_IMG" > "$FAT32_FSCK_LOG" 2>&1; then
    KEEP_WORK=1
    cat "$FAT32_FSCK_LOG" >&2
    echo "ERROR: fsck.fat reported FAT32 errors" >&2
    exit 1
fi

echo "[paired-storage] PASS: ext4_fat32_images, ALL DONE, e2fsck, fsck.fat"
