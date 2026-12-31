#!/usr/bin/env python3
#
# Project Tsukasa - Service Supervisor Restart Recovery Test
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

"""Exercise repeated notifyd failure and supervisor recovery in headless QEMU."""

import argparse
import os
import re
import sys
import tempfile
import time

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)

from qemu_harness import QemuHarness, QemuHarnessError, find_tool  # noqa: E402


SERVICE_STATUS_RE = re.compile(r"(?m)^notifyd\s+(\d+)\s+(\d+)\s+running\r+\n")
SERVICE_START_RE = re.compile(
    r"(?m)^\[supervisord\] starting notifyd \(/bin/notifyd\.elf\) pid=(\d+)\r+\n"
)
NOTIFY_LISTENER = "[notifyd] Notification daemon listening on /tmp/vnotif.sock"


def remaining_time(deadline, stage):
    remaining = deadline - time.monotonic()
    if remaining <= 0:
        raise QemuHarnessError(f"Timed out during {stage}")
    return remaining


def query_notifyd(vm, deadline):
    """Query the supervisor over its guest AF_UNIX status socket and parse notifyd."""
    offset = vm.serial_offset()
    vm.send_text("/bin/supervisord --list > /dev/tty0\n")
    match = vm.wait_for_serial(
        SERVICE_STATUS_RE.pattern,
        timeout=remaining_time(deadline, "supervisor status query"),
        regex=True,
        from_offset=offset,
    )
    parsed = SERVICE_STATUS_RE.search(match)
    if not parsed:
        raise QemuHarnessError(f"Could not parse notifyd status row: {match!r}")
    return int(parsed.group(1)), int(parsed.group(2))


def run_test(args):
    if args.out_dir:
        os.makedirs(args.out_dir, exist_ok=True)
    out_dir = tempfile.mkdtemp(prefix="tsukasa-service-restart-", dir=args.out_dir)
    print(f"[service-restart] evidence_dir={out_dir}")
    harness = QemuHarness(
        out_dir=out_dir,
        iso=os.path.abspath(args.iso),
        smp=args.smp,
        mem=args.mem,
        qmp_port=0,
    )

    # Bound emulator startup and teardown as well as the guest milestones.
    timeout_bin = find_tool("timeout")
    original_command = harness.build_command

    def bounded_command():
        return [
            timeout_bin, "--foreground", "--kill-after=10s", f"{args.timeout + 15}s",
            *original_command(),
        ]

    harness.build_command = bounded_command
    with harness as vm:
        deadline = time.monotonic() + args.timeout
        vm.wait_for_serial(
            args.ready_serial,
            timeout=remaining_time(deadline, "desktop readiness"),
        )
        if args.boot_wait > 0:
            time.sleep(min(args.boot_wait, remaining_time(deadline, "desktop settle delay")))
        vm.click(*args.terminal_click, wait_after=0.4)

        initial_pid, initial_restarts = query_notifyd(vm, deadline)
        if initial_restarts != 0:
            raise QemuHarnessError(
                f"Fresh boot had unexpected notifyd restart count {initial_restarts}"
            )
        if initial_pid <= 0:
            raise QemuHarnessError(f"Supervisor reported invalid initial notifyd PID {initial_pid}")

        initial_log = vm.get_serial_log()
        starts = list(SERVICE_START_RE.finditer(initial_log))
        if not starts or int(starts[0].group(1)) != initial_pid:
            raise QemuHarnessError(
                f"Initial supervisor PID does not match status PID {initial_pid}"
            )
        if initial_log.count(NOTIFY_LISTENER) < 1:
            raise QemuHarnessError("Initial notifyd did not report a bound notification listener")

        current_pid = initial_pid
        for restart_number in range(1, args.restarts + 1):
            event_offset = vm.serial_offset()
            listener_count_before = vm.get_serial_log().count(NOTIFY_LISTENER)
            print(f"[service-restart] terminate notifyd pid={current_pid} cycle={restart_number}")
            vm.send_text(f"/bin/kill -TERM {current_pid}\n")

            vm.wait_for_serial(
                r"\[supervisord\] notifyd exited, restart in \d+s",
                timeout=remaining_time(deadline, f"notifyd exit detection {restart_number}"),
                regex=True,
                from_offset=event_offset,
            )
            start_event = vm.wait_for_serial(
                SERVICE_START_RE.pattern,
                timeout=remaining_time(deadline, f"notifyd restart {restart_number}"),
                regex=True,
                from_offset=event_offset,
            )
            start_match = SERVICE_START_RE.search(start_event)
            if not start_match:
                raise QemuHarnessError(f"Could not parse notifyd start event: {start_event!r}")
            started_pid = int(start_match.group(1))
            if started_pid == current_pid:
                raise QemuHarnessError(
                    f"notifyd restart reused old PID {current_pid} on cycle {restart_number}"
                )

            vm.wait_for_serial(
                NOTIFY_LISTENER,
                timeout=remaining_time(deadline, f"notifyd listener recovery {restart_number}"),
                from_offset=event_offset,
            )
            listener_count_after = vm.get_serial_log().count(NOTIFY_LISTENER)
            if listener_count_after != listener_count_before + 1:
                raise QemuHarnessError(
                    "Expected exactly one new notifyd listener marker after restart "
                    f"{restart_number}, got {listener_count_after - listener_count_before}"
                )

            status_pid, restart_count = query_notifyd(vm, deadline)
            if status_pid != started_pid:
                raise QemuHarnessError(
                    f"Supervisor PID {status_pid} did not match started notifyd PID {started_pid}"
                )
            if restart_count != restart_number:
                raise QemuHarnessError(
                    f"notifyd restart counter was {restart_count}, expected {restart_number}"
                )

            print(
                f"[service-restart] recovered cycle={restart_number} "
                f"old_pid={current_pid} new_pid={status_pid} "
                f"restart_count={restart_count} listener=ready"
            )
            current_pid = status_pid

        vm.assert_no_crashes()

    print(
        f"[service-restart] PASS cycles={args.restarts} "
        f"final_pid={current_pid} restart_count={args.restarts}"
    )


def main():
    parser = argparse.ArgumentParser(
        description="Verify supervisor recovery after repeated notifyd termination in QEMU"
    )
    parser.add_argument("--iso", default="tsukasa.iso", help="Path to bootable Tsukasa ISO")
    parser.add_argument(
        "--out-dir",
        default=None,
        help="QEMU evidence directory (default: unique /tmp directory)",
    )
    parser.add_argument("--restarts", type=int, default=3, help="Number of failure/recovery cycles")
    parser.add_argument("--smp", type=int, default=2, help="Number of guest vCPUs")
    parser.add_argument("--mem", default="256", help="Guest RAM in MiB")
    parser.add_argument("--boot-wait", type=float, default=5.0, help="Settle time after desktop ready")
    parser.add_argument(
        "--timeout",
        type=float,
        default=60.0,
        help="Overall timeout for the bounded VM run",
    )
    parser.add_argument(
        "--ready-serial",
        default="[vanilla] Listening for client connections.",
        help="Serial marker indicating that the desktop and terminal are ready",
    )
    parser.add_argument(
        "--terminal-click",
        type=int,
        nargs=2,
        metavar=("X", "Y"),
        default=(236, 120),
        help="Terminal x,y coordinates to focus before sending guest commands",
    )
    args = parser.parse_args()
    if args.restarts < 1:
        parser.error("--restarts must be at least 1")
    if args.timeout <= 0:
        parser.error("--timeout must be positive")

    try:
        run_test(args)
    except Exception as exc:
        print(f"[service-restart] FAILED: {exc}", file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
