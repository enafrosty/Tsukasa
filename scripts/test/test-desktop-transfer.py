#!/usr/bin/env python3
#
# Project Tsukasa - QEMU Desktop File Transfer Test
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

"""Verify file drag-and-drop and clipboard transfer in the desktop under QEMU."""

import argparse
import os
import re
import sys
import tempfile
import time

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)

from qemu_harness import QemuHarness, QemuHarnessError, find_tool, region_diff_ratio  # noqa: E402


TRANSFER_TEXT = "TsukasaTransferCheck"
TEXT_REGION = (280, 135, 540, 149)
FILE_LIST_REGION = (164, 486, 626, 710)


def create_run_dir(parent):
    if parent:
        os.makedirs(parent, exist_ok=True)
    return tempfile.mkdtemp(prefix="tsukasa-desktop-transfer-", dir=parent)


def require_delta(width, before, after, region, threshold, message):
    delta = region_diff_ratio(width, before, after, *region)
    if delta <= threshold:
        raise QemuHarnessError(f"{message}: pixel delta {delta:.4f} <= {threshold:.4f}")
    return delta


def require_match(width, expected, actual, region, threshold, message):
    delta = region_diff_ratio(width, expected, actual, *region)
    if delta > threshold:
        raise QemuHarnessError(f"{message}: pixel delta {delta:.4f} > {threshold:.4f}")
    return delta


def run_transfer(args):
    run_dir = create_run_dir(args.out_dir)
    vm = QemuHarness(
        out_dir=run_dir,
        iso=args.iso,
        smp=2,
        mem="256",
        qmp_port=0,
    )
    timeout_bin = find_tool("timeout")
    original_build_command = vm.build_command

    def build_bounded_command():
        return [
            timeout_bin,
            "--foreground",
            "--signal=TERM",
            "--kill-after=10s",
            f"{int(args.timeout_seconds)}s",
            *original_build_command(),
        ]

    vm.build_command = build_bounded_command
    print(f"[desktop-transfer] evidence directory: {run_dir}")

    try:
        with vm as desktop:
            desktop.wait_for_serial("[vanilla] Listening for client connections.", timeout=45)
            time.sleep(args.boot_wait)
            width, height, _ = desktop.screendump("desktop-startup")
            if (width, height) != (1280, 800):
                raise QemuHarnessError(
                    f"Unexpected framebuffer size {width}x{height}; expected 1280x800"
                )
            for title in ("Terminal", "File Manager"):
                if f"title='{title}'" not in desktop.get_serial_log():
                    raise QemuHarnessError(f"Desktop startup window missing from serial log: {title}")
            desktop.assert_no_crashes()

            # Create the source file from the terminal, then open Notepad and save
            # its empty text area as the visual baseline for the transfer checks.
            desktop.click(236, 120, wait_after=0.4)
            desktop.send_text(f"echo {TRANSFER_TEXT} > /tmp/test.txt\n")
            time.sleep(0.8)

            offset = desktop.serial_offset()
            desktop.click(620, 759, wait_after=0.8)
            notepad_match = desktop.wait_for_serial(
                r"Created window id=(\d+) title='Notepad'",
                regex=True,
                timeout=20,
                from_offset=offset,
            )
            window_id = re.search(r"window id=(\d+)", notepad_match).group(1)
            desktop.wait_for_serial(
                f"ack_configure: window {window_id} serial 1 applied", timeout=20, from_offset=offset
            )
            _, _, empty_text = desktop.screendump("notepad-empty")

            # Navigate File Manager to /tmp. Its single file row has a stable
            # position in the stock desktop layout used by the visual test.
            desktop.click(580, 759, wait_after=0.7)
            _, _, before_navigation = desktop.screendump("file-manager-before-tmp")
            desktop.click(99, 581, wait_after=0.8)
            _, _, files_in_tmp = desktop.screendump("file-manager-tmp")
            file_delta = require_delta(
                width,
                before_navigation,
                files_in_tmp,
                FILE_LIST_REGION,
                0.01,
                "File Manager did not update its /tmp listing",
            )

            # Drag /tmp/test.txt from the visible row into Notepad's text area.
            desktop.drag(220, 500, steps=20, dx=19, dy=-13, delay=0.07, wait_after=1.0)
            desktop.click(701, 201, wait_after=0.3)
            _, _, dropped = desktop.screendump("notepad-after-drop")
            drop_delta = require_delta(
                width,
                empty_text,
                dropped,
                TEXT_REGION,
                0.002,
                "Dropping /tmp/test.txt did not populate Notepad",
            )

            # Exercise the actual clipboard path and verify both removal and
            # restoration of the dropped text. The comparison region excludes
            # the second line where the caret can blink.
            desktop.send_key("ctrl-a", delay=0.2)
            desktop.send_key("ctrl-x", delay=0.5)
            _, _, cut = desktop.screendump("notepad-after-cut")
            cut_delta = require_delta(
                width,
                dropped,
                cut,
                TEXT_REGION,
                0.002,
                "Ctrl-X did not remove the selected dropped text",
            )
            require_match(
                width,
                empty_text,
                cut,
                TEXT_REGION,
                0.002,
                "Ctrl-X did not return Notepad to its empty text state",
            )

            desktop.send_key("ctrl-v", delay=0.6)
            _, _, pasted = desktop.screendump("notepad-after-paste")
            paste_delta = require_match(
                width,
                dropped,
                pasted,
                TEXT_REGION,
                0.002,
                "Ctrl-V did not restore the dropped text",
            )

            # Replace the pasted text with the same text typed through QMP.
            # A newline matches echo's file content, and the comparison only
            # includes the first text row to avoid the caret blink lane.
            desktop.send_key("ctrl-a", delay=0.2)
            desktop.send_text(TRANSFER_TEXT + "\n")
            time.sleep(0.5)
            _, _, typed = desktop.screendump("notepad-after-typing")
            typed_delta = require_match(
                width,
                dropped,
                typed,
                TEXT_REGION,
                0.002,
                "Typed text does not match the file dropped into Notepad",
            )

            desktop.assert_no_crashes()
            print(
                f"[desktop-transfer] PASS file_listing={file_delta:.4f} "
                f"drop={drop_delta:.4f} cut={cut_delta:.4f} "
                f"paste_match={paste_delta:.4f} typed_match={typed_delta:.4f}"
            )
            print(f"[desktop-transfer] serial={vm.serial_path}")
            print(f"[desktop-transfer] evidence={run_dir}")
            return 0
    except Exception:
        print(f"[desktop-transfer] FAILED; evidence retained at {run_dir}", file=sys.stderr)
        raise


def main():
    parser = argparse.ArgumentParser(
        description="Verify file drag-and-drop and Ctrl-X/Ctrl-V text transfer in QEMU"
    )
    parser.add_argument("--iso", default="tsukasa.iso", help="Path to tsukasa.iso")
    parser.add_argument("--out-dir", default=None, help="Parent directory for unique run evidence")
    parser.add_argument(
        "--boot-wait", type=float, default=4.0, help="Seconds to wait after desktop readiness"
    )
    parser.add_argument("--timeout-seconds", type=float, default=120.0, help="External QEMU timeout")
    args = parser.parse_args()
    if args.boot_wait < 0 or args.timeout_seconds <= 0:
        parser.error("boot wait must be non-negative and timeout must be positive")
    if not os.path.isfile(args.iso):
        parser.error(f"ISO does not exist: {args.iso}")
    sys.exit(run_transfer(args))


if __name__ == "__main__":
    main()
