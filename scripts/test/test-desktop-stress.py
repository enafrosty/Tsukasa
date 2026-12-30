#!/usr/bin/env python3
#
# Project Tsukasa - QEMU Desktop Lifecycle Stress Test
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

"""Exercise repeated desktop app launch, input, window state, and close cycles in QEMU."""

import argparse
import os
import re
import subprocess
import sys
import tempfile
import time

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)

from qemu_harness import (  # noqa: E402
    QemuHarness,
    QemuHarnessError,
    find_tool,
    region_diff_ratio,
)


SCREEN_SIZE = (1280, 800)
CALCULATOR_REGION = (840, 90, 1240, 570)
CALCULATOR_DISPLAY_REGION = (1020, 150, 1165, 218)
CALCULATOR_DOCK = (660, 759)
# Calculator is placed at x=860 with a 320 px width. These positions target
# the titlebar's maximize and close controls at the stock 1280x800 mode.
CALCULATOR_MAXIMIZE = (1152, 97)
CALCULATOR_CLOSE = (1168, 97)
CALCULATOR_WINDOW_RE = re.compile(r"Created window id=(\d+) title='Calculator' \(320x420\)")


def create_unique_run_dir(parent):
    if parent:
        os.makedirs(parent, exist_ok=True)
    return tempfile.mkdtemp(prefix="tsukasa-desktop-stress-", dir=parent)


def assert_screen_change(width, before, after, region, threshold, message):
    x0, y0, x1, y1 = region
    ratio = region_diff_ratio(width, before, after, x0, y0, x1, y1)
    if ratio <= threshold:
        raise QemuHarnessError(f"{message}: pixel delta {ratio:.4f} <= {threshold:.4f}")
    return ratio


def run_stress(args):
    run_dir = create_unique_run_dir(args.out_dir)
    disk = os.path.join(run_dir, "desktop-stress-disk.img")
    qemu_img = find_tool("qemu-img")
    subprocess.check_call(
        [qemu_img, "create", "-f", "raw", disk, "64M"],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )

    vm = QemuHarness(
        out_dir=run_dir,
        iso=args.iso,
        extra_disks=[disk],
        storage="ide",
        machine="pc",
        firmware="bios",
        smp=2,
        mem="256",
        qmp_port=0,
    )
    duration_seconds = args.duration_minutes * 60
    timeout_bin = find_tool("timeout")
    original_build_command = vm.build_command

    def build_bounded_command():
        # QemuHarness supplies -no-reboot. Keep an external timeout around the
        # emulator too, with room for the requested run and normal teardown.
        bounded_seconds = int(duration_seconds + args.timeout_grace_seconds)
        return [
            timeout_bin,
            "--foreground",
            "--signal=TERM",
            "--kill-after=10s",
            f"{bounded_seconds}s",
            *original_build_command(),
        ]

    vm.build_command = build_bounded_command
    completed = 0

    print(f"[desktop-stress] evidence directory: {run_dir}")
    print(
        f"[desktop-stress] duration={args.duration_minutes:g}m, "
        f"cycle_limit={args.cycles or 'none'}, pause={args.pause:g}s"
    )

    try:
        with vm as desktop:
            time.sleep(args.boot_wait)
            width, height, baseline = desktop.screendump("desktop-baseline")
            if (width, height) != SCREEN_SIZE:
                raise QemuHarnessError(
                    f"Unexpected framebuffer size {width}x{height}; expected {SCREEN_SIZE[0]}x{SCREEN_SIZE[1]}"
                )
            startup_serial = desktop.get_serial_log()
            for title in ("Terminal", "Task Manager", "File Manager"):
                if f"title='{title}'" not in startup_serial:
                    raise QemuHarnessError(f"Desktop startup window missing from serial log: {title}")
            desktop.assert_no_crashes()
            # Measure the configured endurance window from a ready desktop,
            # excluding QEMU startup and the boot wait.
            deadline = time.monotonic() + duration_seconds
            started = time.monotonic()

            while time.monotonic() < deadline and (not args.cycles or completed < args.cycles):
                cycle = completed + 1
                serial_offset = desktop.serial_offset()
                desktop.click(*CALCULATOR_DOCK, wait_after=0.35)
                created = desktop.wait_for_serial(
                    CALCULATOR_WINDOW_RE.pattern,
                    regex=True,
                    timeout=args.action_timeout,
                    from_offset=serial_offset,
                )
                window_id = CALCULATOR_WINDOW_RE.fullmatch(created).group(1)

                def wait_for_configure(serial, offset):
                    desktop.wait_for_serial(
                        f"ack_configure: window {window_id} serial {serial} applied",
                        timeout=args.action_timeout,
                        from_offset=offset,
                    )

                wait_for_configure(1, serial_offset)
                _, _, opened = desktop.screendump(
                    f"cycle-{cycle:05d}-opened", save_png=(cycle == 1)
                )
                open_delta = assert_screen_change(
                    width,
                    baseline,
                    opened,
                    CALCULATOR_REGION,
                    0.02,
                    f"cycle {cycle}: Calculator did not appear",
                )

                _, _, before_input = desktop.screendump(
                    f"cycle-{cycle:05d}-before-input", save_png=False
                )
                desktop.send_text("7*6\n", delay=0.02)
                time.sleep(0.2)
                _, _, after_input = desktop.screendump(
                    f"cycle-{cycle:05d}-after-input", save_png=(cycle == 1)
                )
                input_delta = assert_screen_change(
                    width,
                    before_input,
                    after_input,
                    CALCULATOR_DISPLAY_REGION,
                    0.003,
                    f"cycle {cycle}: Calculator did not react to keyboard input",
                )

                offset = desktop.serial_offset()
                desktop.click(*CALCULATOR_MAXIMIZE, wait_after=0.45)
                wait_for_configure(2, offset)
                _, _, maximized = desktop.screendump(
                    f"cycle-{cycle:05d}-maximized", save_png=False
                )
                max_delta = assert_screen_change(
                    width,
                    after_input,
                    maximized,
                    CALCULATOR_REGION,
                    0.02,
                    f"cycle {cycle}: Calculator maximize did not change its frame",
                )

                # The maximized titlebar is at the top edge; use the existing
                # visual test's established maximize/restore hit location.
                offset = desktop.serial_offset()
                desktop.click(1252, 40, wait_after=0.45)
                wait_for_configure(3, offset)
                _, _, restored = desktop.screendump(
                    f"cycle-{cycle:05d}-restored", save_png=False
                )
                restore_delta = assert_screen_change(
                    width,
                    maximized,
                    restored,
                    CALCULATOR_REGION,
                    0.02,
                    f"cycle {cycle}: Calculator restore did not change its frame",
                )

                desktop.click(*CALCULATOR_CLOSE, wait_after=0.5)
                _, _, closed = desktop.screendump(
                    f"cycle-{cycle:05d}-closed",
                    save_png=(cycle == 1 or (cycle % args.evidence_every) == 0),
                )
                close_delta = assert_screen_change(
                    width,
                    restored,
                    closed,
                    CALCULATOR_REGION,
                    0.02,
                    f"cycle {cycle}: Calculator close did not remove its frame",
                )
                desktop.assert_no_crashes()

                completed += 1
                elapsed = time.monotonic() - started
                print(
                    f"[desktop-stress] cycle={cycle} PASS "
                    f"open={open_delta:.4f} input={input_delta:.4f} "
                    f"maximize={max_delta:.4f} restore={restore_delta:.4f} "
                    f"close={close_delta:.4f} elapsed={elapsed:.1f}s"
                )
                if args.pause > 0:
                    time.sleep(min(args.pause, max(0, deadline - time.monotonic())))

            if completed == 0:
                raise QemuHarnessError("No desktop lifecycle cycles completed")
            if args.cycles and completed != args.cycles:
                raise QemuHarnessError(
                    f"Requested {args.cycles} cycles but only {completed} completed before the duration elapsed"
                )
            final_serial = desktop.get_serial_log()
            creations_in_log = len(CALCULATOR_WINDOW_RE.findall(final_serial))
            if creations_in_log != completed:
                raise QemuHarnessError(
                    f"Serial evidence has {creations_in_log} Calculator creations for {completed} cycles"
                )
            desktop.assert_no_crashes()
            desktop.screendump("desktop-final")

            elapsed = time.monotonic() - started
            print(
                f"[desktop-stress] PASS cycles={completed} "
                f"calculator_creations={creations_in_log} elapsed={elapsed:.1f}s"
            )
            print(f"[desktop-stress] serial={vm.serial_path}")
            print(f"[desktop-stress] final_capture={os.path.join(run_dir, 'desktop-final.png')}")
            return 0
    except Exception:
        print(f"[desktop-stress] FAILED; evidence retained at {run_dir}", file=sys.stderr)
        raise


def main():
    parser = argparse.ArgumentParser(
        description="Repeatedly launch, exercise, resize, and close a desktop app in QEMU"
    )
    parser.add_argument("--iso", default="tsukasa.iso", help="Path to tsukasa.iso")
    parser.add_argument(
        "--duration-minutes",
        type=float,
        default=60.0,
        help="Run until this duration elapses (default: 60 minutes)",
    )
    parser.add_argument(
        "--cycles",
        type=int,
        default=0,
        help="Stop after this many completed cycles (0 uses duration only)",
    )
    parser.add_argument("--pause", type=float, default=0.25, help="Pause between cycles in seconds")
    parser.add_argument("--boot-wait", type=float, default=12.0, help="Seconds to wait for desktop boot")
    parser.add_argument("--action-timeout", type=float, default=30.0, help="Per-action QMP/serial timeout")
    parser.add_argument(
        "--timeout-grace-seconds",
        type=float,
        default=120.0,
        help="Extra external timeout after the requested run duration",
    )
    parser.add_argument("--evidence-every", type=int, default=60, help="Keep a PNG every N cycles")
    parser.add_argument("--out-dir", default=None, help="Parent directory for unique run evidence")
    args = parser.parse_args()
    if (
        args.duration_minutes <= 0
        or args.cycles < 0
        or args.pause < 0
        or args.timeout_grace_seconds <= 0
    ):
        parser.error("duration and timeout grace must be positive; cycles and pause must be non-negative")
    if args.evidence_every < 1:
        parser.error("--evidence-every must be at least 1")
    if not os.path.isfile(args.iso):
        parser.error(f"ISO does not exist: {args.iso}")
    sys.exit(run_stress(args))


if __name__ == "__main__":
    main()
