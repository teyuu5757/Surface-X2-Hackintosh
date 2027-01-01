#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Exercise a temporary, read-only copy of the three-entry diagnostic in TCG."""
import argparse
import os
from pathlib import Path
import re
import select
import shutil
import socket
import subprocess as sp
import sys
import tempfile
import time

sys.path[:0] = [str(Path(__file__).resolve().parents[2] / folder) for folder in ("installer", "userspace", "kernel", "tests/kernel")]
import media
from k27_full import observe, stop_before_userspace, virt_adt
from kc_guest import check_native_state, console, NATIVE_MESSAGES
from surface_tree import check_tree

LOGS = media.WORK / "logs"
REFUSALS = {
    "bad-disk": b"unsupported inputs", "bad-module": b"boot refused",
    "missing-module": b"boot refused", "missing-slot": b"boot refused",
    "wrong-args": b"unsupported inputs", "no-initrd": b"unsupported inputs",
    "wrong-kernel": b"boot refused", "stale-slot": b"boot refused",
}
CASES = ("m3", "checkpoint", "fallback", *REFUSALS)


def check_result(regs, pc, reaped, status):
    values = dict((name, int(value, 16)) for name, value in
                  re.findall(r"\b(PC|X0[0-7])=([a-fA-F0-9]+)\b", regs))
    if "EL0t" not in regs or values.get("PC") != pc:
        raise ValueError("not at the EL0 result function")
    if not 1 < reaped < (1 << 31) or status != 42 << 8:
        raise ValueError("kernel did not reap a child with exit 42 and no signal")
    expected = (1, 1, reaped, reaped, status, reaped, 1, 4096)
    if any(values.get(f"X{i:02}") != value for i, value in enumerate(expected)):
        raise ValueError("PID 1 results disagree with XNU wait4 or hardware profile")


class Result:
    def __init__(self, pc, bounds, screen):
        self.pc, self.bounds, self.screen = pc, bounds, screen

    def observe(self, request, monitor, read, log, symbols, deadline, sample):
        while time.monotonic() < deadline:
            state = request("query-status")
            if not state["running"]:
                break
            if read("_debugger_panic_str", 8):
                raise RuntimeError("guest panic before PID 1 report")
            time.sleep(0.05)
        else:
            raise TimeoutError("no PID 1 report")
        if state["status"] != "debug":
            raise RuntimeError("unexpected guest stop")
        pid, status = read("_surface_m3_wait_pid"), read("_surface_m3_wait_status")
        check_result(monitor("info registers"), self.pc, pid, status)
        check_native_state(read, self.bounds, sample, modules=1)
        if read("_cs_validate_page_bad_hash", 8):
            raise ValueError("a signature page was rejected")
        buf = console(read, monitor)
        for message in (*NATIVE_MESSAGES, b"loaded external trust cache module: 0",
                        b"attempting to load /sbin/launchd", f"Surface M3: PID 1 reaped pid={pid} status={status:#x}".encode()):
            if message not in buf:
                raise ValueError(f"missing kernel message {message!r}")
        irq = read("_armcpu_timer_interrupts", 8)
        request("screendump", filename=str(self.screen))
        log.extend(f"\nQMP EL2t stage=3 POST=passed AMFI=1 Sandbox=1 static_modules=1 bad_hash=0 "
                   f"timer_irqs={irq} panic=0\nQMP root=md0 readonly_mockfs=1 cross_page_match=1\n"
                   f"QMP EL0t report=1 pid=1 fork={pid} probe={pid} wait4={pid} kernel_pid={pid} "
                   f"status={status:#x} exit_code=42 sig=0 hw.ncpu=1 hw.pagesize=4096\n".encode())
        return True


def result_rows(path):
    # XNU's bitmap console has 16-pixel rows. Ignore unrelated early logs
    # (which can wrap differently), keep the report and the final blank line.
    kind, dimensions, maximum, pixels = path.read_bytes().split(b"\n", 3)
    width, height = map(int, dimensions.split())
    size = width * 3 * (9 * 16 + height % 16)
    if (kind != b"P6" or maximum != b"255" or len(pixels) != width * height * 3 or
            size > len(pixels) or not any(pixels[-size:])):
        raise ValueError("missing ramfb console")
    return dimensions, pixels[-size:]


class Hold:
    """Fresh, uninterrupted boot. Compare the result to this run's verified EL0 report."""
    def __init__(self, bounds, screen, seconds):
        self.bounds, self.screen, self.seconds = bounds, screen, seconds
        self.reference = result_rows(LOGS / "m3-1.ppm")

    def observe(self, request, monitor, read, log, symbols, deadline, sample):
        while not read("_surface_m3_wait_pid"):
            if read("_debugger_panic_str", 8) or time.monotonic() >= deadline:
                raise RuntimeError("no completed wait4 on the uninterrupted boot")
            time.sleep(0.1)
        start = time.monotonic()
        previous = 0
        for elapsed in sorted({1, self.seconds // 2, self.seconds}):
            time.sleep(max(0, start + elapsed - time.monotonic()))
            check_native_state(read, self.bounds, sample, modules=1)
            ticks = read("_armcpu_timer_interrupts", 8)
            if (not request("query-status")["running"] or ticks <= previous or
                    read("_surface_m3_wait_status") != 42 << 8 or read("_cs_validate_page_bad_hash", 8)):
                raise ValueError("unexpected state during result display")
            request("screendump", filename=str(self.screen))
            if result_rows(self.screen) != self.reference:
                raise ValueError("screen differs from the verified PID 1 report")
            log.extend(f"\nQMP no_debugger=1 elapsed={elapsed}s timer_irqs={ticks} panic=0 report_match=1\n".encode())
            previous = ticks
        return True


def inject_fault(menu, case):
    if case in ("bad-disk", "bad-module"):
        path = menu / ("m3.img" if case == "bad-disk" else "m3.kc.trustcache")
        data = bytearray(path.read_bytes())
        data[len(data) // 2] ^= 1
        path.write_bytes(data)
    elif case == "missing-module":
        (menu / "m3.kc.trustcache").unlink()
    elif case == "missing-slot":
        shutil.copyfile(menu / "checkpoint.macho.adt", menu / "m3.kc.adt")
    elif case == "stale-slot":
        tree = menu / "m3.kc.adt"
        data = bytearray(tree.read_bytes())
        data[data.index(b"TrustCache\0") + 36] = 1
        tree.write_bytes(data)
    elif case == "wrong-kernel":
        shutil.copyfile(menu / "checkpoint.macho", menu / "m3.kc")
    elif case in ("wrong-args", "no-initrd"):
        remove = b" rd=md0" if case == "wrong-args" else b'initrd = "m3.img"\n'
        (menu / "unixnu.toml").write_bytes(media.CONFIG.replace(remove, b""))


def run(args, case, inputs, name):
    m2, symbols, bounds, sample, record = inputs
    start = time.monotonic()
    deadline = start + args.timeout
    log = bytearray()
    screen = LOGS / (name + ".ppm")
    output = LOGS / (name + ".log")
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        copy = work / "test"
        shutil.copytree(media.OUTPUT, copy)
        menu = copy / media.MENU
        # Retain the real menu, code, disk and seed. Only virt's GIC differs.
        for file in ("checkpoint.macho.adt", "m3.kc.adt"):
            tree = menu / file
            tree.write_bytes(virt_adt(tree.read_bytes()))
        check_tree((menu / "m3.kc.adt").read_bytes(), record, emulated=True)
        inject_fault(menu, case)
        sock, debug = work / "qmp.sock", work / "stop.sock"
        cmd = [args.qemu, "-M", "virt,gic-version=3,virtualization=on", "-cpu", "max,cntfrq=19200000",
               "-smp", "1", "-accel", "tcg", "-m", "8192", "-L", args.firmware.parent, "-bios", args.firmware,
               "-nodefaults", "-no-reboot", "-no-shutdown", "-display", "none", "-serial", "stdio",
               "-monitor", "none", "-nic", "none", "-device", "ramfb", "-drive",
               f"if=none,id=test,format=raw,readonly=on,file=fat:ro:{copy}", "-device", "virtio-blk-pci,drive=test",
               "-qmp", f"unix:{sock},server=on,wait=off"]
        observer = None
        if case == "hold":
            observer = Hold(bounds, screen, args.hold)
        if case == "m3":
            table = sp.check_output(["xcrun", "nm", media.WORK / "launchd"], text=True)
            pc = int(re.search(r"^([a-f0-9]+) . _finish$", table, re.M)[1], 16)
            observer = Result(pc, bounds, screen)
            cmd += ["-S", "-gdb", f"unix:{debug},server=on,wait=off"]
        key = None if case == "fallback" else b"2" if case == "checkpoint" else b"3"
        end = b"Surface Probe M1 v1.3" if case == "fallback" else b"before EBS EL2"
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as client, sp.Popen(
                cmd, stdin=sp.PIPE, stdout=sp.PIPE, stderr=sp.STDOUT) as proc:
            try:
                if case == "m3":
                    stop_before_userspace(client, debug, pc, proc, deadline)
                while time.monotonic() < deadline:
                    if not select.select([proc.stdout], [], [], 0.5)[0]:
                        continue
                    chunk = os.read(proc.stdout.fileno(), 65536)
                    if not chunk:
                        break
                    log.extend(chunk)
                    if key and b"menu: shown 3 entries" in log:
                        proc.stdin.write(key)
                        proc.stdin.flush()
                        key = None
                    if b"firmware retained" in log or end in log:
                        break
                selected = b"m1" if case == "fallback" else b"m2" if case == "checkpoint" else b"m3"
                if (b"menu: shown 3 entries, default 0 'm1'" not in log or
                        b"boot: entry '" + selected + b"'" not in log):
                    raise ValueError("wrong menu selection")
                if case in REFUSALS:
                    if b"before EBS" in log or REFUSALS[case] not in log or b"firmware retained" not in log:
                        raise ValueError("expected rejection before exiting boot services")
                elif case == "fallback":
                    if end not in log or b"before EBS" in log:
                        raise ValueError("expected M1 after timeout")
                elif case == "checkpoint":
                    if b"SURFACE-M2 " + end not in log or not observe(
                            sock, log, m2, deadline, goal="checkpoint", screenshot=screen):
                        raise ValueError("M2 checkpoint not reached")
                elif b"SURFACE-M3 " + end not in log or b"SURFACE-M3 read-only md0" not in log or not observe(
                        sock, log, symbols, deadline, sample=sample, kc_test=observer):
                    raise ValueError("M3 report not reached")
            finally:
                proc.terminate()
                try:
                    proc.wait(5)
                except sp.TimeoutExpired:
                    proc.kill()
                    proc.wait()
                output.write_bytes(re.sub(rb"\033\[[0-9;=?]*[a-zA-Z]", b"", log).replace(b"\r", b""))
    print(f"PASS {name} in {time.monotonic()-start:.1f}s", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--case", choices=("all", *CASES), default="all")
    parser.add_argument("--repeat", type=int, default=3, help="number of independent M3 boots")
    parser.add_argument("--timeout", type=int, default=60)
    parser.add_argument("--hold", type=int, default=0, metavar="SECONDS",
                        help="also check the report on a fresh boot without GDB (at least 60 s)")
    args = parser.parse_args()
    if args.repeat < 1 or args.timeout < 1:
        parser.error("repeat and timeout must be positive")
    if args.hold and (args.hold < 60 or args.case not in ("m3", "all")):
        parser.error("--hold needs an M3 reference boot and at least 60 seconds")
    LOGS.mkdir(exist_ok=True)
    inputs = media.inputs()
    media.verify(media.OUTPUT, inputs[-1])
    for case in CASES if args.case == "all" else (args.case,):
        for n in range(args.repeat if case == "m3" else 1):
            run(args, case, inputs, f"{case}-{n+1}" if case == "m3" else case)
        if args.hold and case == "m3":
            run(args, "hold", inputs, "hold")
    media.verify(media.OUTPUT, inputs[-1])


if __name__ == "__main__":
    main()
