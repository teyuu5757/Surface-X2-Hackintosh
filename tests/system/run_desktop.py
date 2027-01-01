#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Boot the prepared 26C60 disk via its own USB ESP using an offline clone."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess as sp
import tempfile
import time

from run_qemu import command, console, observe
from data_clone import check_data, fingerprint, clone_drive
from collection import DESKTOP, DESKTOP_KERNEL, kc
from desktop import evidence
from desktop_disk import verified_esp

BASE = DESKTOP / "virt-apfs"


class DesktopCheck:
    def __init__(self, output, seconds, gui=False):
        self.output = output
        self.seconds = seconds
        self.gui = gui

    def failure(self, request, monitor, read):
        request("stop")
        request("screendump", filename=str(self.output / "panic.ppm"))
        try:
            (self.output / "panic-console.log").write_bytes(console(read, monitor))
        except (ValueError, RuntimeError):
            pass
        ptr = read("_debugger_panic_str", 8)
        if ptr:
            try:
                raw = monitor(f"x /512bx {ptr:#x}")
                data = bytes(int(value, 16) for value in re.findall(r"0x([0-9a-fA-F]{2})\b", raw))
                (self.output / "panic-string.txt").write_bytes(data.split(b"\0", 1)[0])
            except (ValueError, RuntimeError):
                pass
        registers = [request("human-monitor-command", **{"command-line": "info registers", "cpu-index": i})
                     for i in range(12)]
        (self.output / "panic-registers.log").write_text("\n".join(registers))
        print("Guest stopped before desktop acceptance", request("query-status")["status"], flush=True)
        return False

    def observe(self, request, monitor, read, log, symbols, deadline, sample):
        frame = False
        gui_ready = not self.gui
        end = deadline
        next_screen = 0
        while time.monotonic() < end:
            if read("_debugger_panic_str", 8) or not request("query-status")["running"]:
                return self.failure(request, monitor, read)
            try:
                request("stop")
                try:
                    if read("_msgbufp", 8):
                        try:
                            buf = console(read, monitor)
                        except (ValueError, RuntimeError):
                            buf = b""
                        if not frame and b"Surface M5 GOP first BGRA frame" in buf:
                            frame = True
                            print("WindowServer submitted its first BGRA frame", flush=True)
                            request("screendump", filename=str(self.output / "first-frame.ppm"))
                            if not self.gui:
                                end = time.monotonic() + self.seconds
                    # The operator confirms the visible, interactive desktop.
                    # The GUI file may be created during the stability interval.
                    # Its contents are checked independently after shutdown.
                    if frame and not gui_ready and (self.output / "desktop-ready").is_file():
                        gui_ready = True
                        end = time.monotonic() + self.seconds
                        request("screendump", filename=str(self.output / "desktop-ready.ppm"))
                        print("Interactive desktop observation started", flush=True)
                    if time.monotonic() >= next_screen:
                        next_screen = time.monotonic() + 30
                        request("screendump", filename=str(self.output / "screen.ppm"))
                        print("APFS stage=%d roles=%d Data I/O=%d processes=%d frame=%s" % (
                            read("_surface_m5_apfs_stage"), read("_surface_m5_mounts"),
                            read("_surface_m5_data_stage"), read("_nprocs"), frame), flush=True)
                finally:
                    request("cont")
            except RuntimeError:
                return self.failure(request, monitor, read)
            # A local operator can send the standard QMP USB HID events while
            # the guest is running, with screenshots kept under output.
            events = self.output / "events.json"
            if frame and events.is_file():
                for batch in json.loads(events.read_text()):
                    request("input-send-event", events=batch)
                    time.sleep(0.15)
                events.unlink()
                print("USB input delivered", flush=True)
            time.sleep(7)
        request("stop")
        request("screendump", filename=str(self.output / "screen.ppm"))
        return (frame and gui_ready and bool(read("_rootvnode", 8)) and
                read("_surface_m5_apfs_stage") == 2 and read("_surface_m5_mounts") == 3 and
                read("_surface_m5_data_stage") == 4 and read("_processor_avail_count") == 12 and
                read("_page_size") == (16384 if os.environ.get("SURFACE_PAGES") == "16" else 4096) and not read("_debugger_panic_str", 8))


def run(cfg):
    source = cfg.disk.resolve()
    before = fingerprint(source)
    if not source.is_relative_to(BASE.resolve()):
        raise ValueError("use the local QEMU 26C60 disk image")
    evidence(BASE, 2)
    verified_esp(BASE / "esp")
    symbols = kc.check_surface_kernel(DESKTOP_KERNEL)
    if not cfg.output.resolve().is_relative_to(BASE.resolve()):
        raise ValueError("choose a local QEMU result directory")
    cfg.output.mkdir(mode=0o700)
    serial = cfg.output / "serial.log"
    with tempfile.TemporaryDirectory(prefix="m5-desktop-") as tmp:
        root = Path(tmp)
        qmp = root / "qmp"
        cmd = command(cfg, BASE / "esp", source, qmp, "apfs", boot_disk=True)
        disk = clone_drive(cmd, source, root)
        check_data(disk, cfg.metadata, written=False, gui=cfg.gui)
        success = False
        with serial.open("wb") as stream:
            child = sp.Popen(cmd, stdin=sp.PIPE, stdout=stream, stderr=sp.STDOUT)
            try:
                deadline = time.monotonic() + cfg.timeout
                selected = False
                while time.monotonic() < deadline and child.poll() is None:
                    log = bytearray(serial.read_bytes())
                    if not selected and b"menu: shown 1 entries" in log:
                        child.stdin.write(b"1")
                        child.stdin.flush()
                        selected = True
                    if b"SURFACE-M5 APFS before EBS EL2" in log:
                        success = observe(qmp, log, symbols, deadline,
                                          kc_test=DesktopCheck(cfg.output, cfg.seconds, cfg.gui))
                        break
                    if b"firmware retained" in log:
                        break
                    time.sleep(0.3)
            finally:
                child.terminate()
                try:
                    child.wait(5)
                except sp.TimeoutExpired:
                    child.kill()
                    child.wait()
        if fingerprint(source) != before:
            raise ValueError("source disk image changed")
        if not success:
            raise RuntimeError("desktop checkpoint or stability test did not complete")
        check_data(disk, cfg.metadata, written=True, gui=cfg.gui)
    print("PASS GOP scanout, stability and APFS Data readback", flush=True)
    if cfg.gui:
        print("PASS GUI-created Data file readback", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("disk", type=Path, help="assembled virtual desktop disk")
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--metadata", type=Path, default=DESKTOP.parent / "verified")
    parser.add_argument("--output", type=Path, default=BASE / "desktop-result")
    parser.add_argument("--gui", action="store_true", help="observe an interactive desktop and verify its test file")
    parser.add_argument("--timeout", type=int, default=2400, help="seconds allowed until first frame or GUI confirmation")
    parser.add_argument("--seconds", type=int, default=1800, help="observation after first frame or GUI confirmation")
    options = parser.parse_args()
    os.umask(0o077)
    run(options)
