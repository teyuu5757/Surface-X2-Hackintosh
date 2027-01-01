#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Boot the actual M4 menu in TCG. Only temporary copies use virt CPU and GIC addresses."""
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

sys.path[:0] = [str(Path(__file__).resolve().parents[2] / folder) for folder in ("platform/smp", "installer", "userspace", "kernel")]
import diagnostic as media
from profiles import WORK, PROFILES, parse_adt, tree, check_tree

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tests/userspace"))
import qemu as m3test
from k27_full import observe, stop_before_userspace, virt_adt
from kc_guest import check_native_state, console, NATIVE_MESSAGES

LOGS = WORK / "logs"
PROFILES_BY_ID = {"m4" + p.tag: p for p in PROFILES}
REFUSALS = {
    "bad-disk": b"unsupported inputs", "bad-module": b"boot refused",
    "bad-args": b"unsupported inputs", "no-initrd": b"unsupported inputs",
    "bad-kernel": b"boot refused", "swap-tree": b"boot refused",
    "wrong-window": b"boot refused", "missing-tree": b"boot refused",
    "low-ram": b"boot refused",
}
CASES = (*PROFILES_BY_ID, "m3", "m2", "m1", *REFUSALS)


def check_result(regs, pc, n, gib):
    values = {key: int(val, 16) for key, val in re.findall(r"\b(PC|X0[0-6])=([0-9a-fA-F]+)\b", regs)}
    expected = (1, 1, n, 4096, n, gib << 10, (gib << 18) | n)
    if "EL0t" not in regs or values.get("PC") != pc or any(
            values.get(f"X{i:02}") != v for i, v in enumerate(expected)):
        raise ValueError(f"incorrect M4 PID 1 report {values}")


def check_cpus(read, symbols, n, log):
    def word(name, index):
        symbols["_m4_item"] = symbols["_" + name] + index * 4
        return read("_m4_item")
    try:
        for i in range(n):
            aff = word("armcpu_smp_seen_mpidr", i) & 0xffffff
            ticks = word("armcpu_core_timer", i) - word("surface_m4_ticks", i)
            sgi = word("armcpu_core_sgi", i) - word("surface_m4_sgi", i)
            work, ipi = word("surface_m4_work", i), word("surface_m4_ipi", i)
            step, fail = word("armcpu_smp_step", i), word("armcpu_smp_fail", i)
            rc = word("armcpu_smp_psci_rc", i)
            log.extend(f"\nCPU {i:2} aff={aff:#x} step={step} fail={fail} rc={rc} "
                       f"ticks={ticks} sgi={sgi} ipi={ipi} work={work}".encode())
            if (aff, step, fail, rc, work, ipi) != (i, 7, 0, 0, 1, 1) or ticks < 2 or sgi < 1:
                raise ValueError(f"CPU {i} did not pass the M4 checks")
    finally:
        symbols.pop("_m4_item", None)


class Result:
    def __init__(self, p, pc, bounds, screen):
        self.p, self.pc, self.bounds, self.screen = p, pc, bounds, screen

    def observe(self, request, monitor, read, log, symbols, deadline, sample):
        n, gib = len(self.p.cores), self.p.gib
        while time.monotonic() < deadline:
            state = request("query-status")
            if not state["running"]:
                break
            if read("_debugger_panic_str", 8):
                raise RuntimeError("guest panic before PID 1 report")
            time.sleep(0.05)
        else:
            raise TimeoutError("no M4 PID 1 report")
        request("screendump", filename=str(self.screen))
        if state["status"] != "debug":
            raise RuntimeError("unexpected guest stop")
        # PID 1 can be rescheduled to any CPU, including the second group.
        registers = [request("human-monitor-command", **{"command-line": "info registers", "cpu-index": i})
                     for i in range(n)]
        reports = [r for r in registers if f"pc={self.pc:016x}" in r.lower()]
        if len(reports) != 1:
            raise ValueError("no unique EL0 result PC")
        check_result(reports[0], self.pc, n, gib)
        check_native_state(read, self.bounds, sample, modules=1, cpus=n)
        if (read("_cs_validate_page_bad_hash", 8) or read("_surface_m4_stage") != 4 or
                read("_surface_m4_result") != (gib << 18) | n or
                read("_armcpu_smp_running") + 1 != n or read("_armcpu_smp_conduit") != 1 or
                read("_processor_avail_count") != n):
            raise ValueError("unexpected kernel, PSCI or signature state")
        check_cpus(read, symbols, n, log)
        base, end = read("_gPhysBase", 8), read("_real_avail_end", 8)
        owned = re.search(rb"ARM64 va=0x[0-9a-f]+ pa=(0x[0-9a-f]+).*? owned=(0x[0-9a-f]+)", log, re.I)
        pages, free = read("_vm_pages_count"), read("_vm_page_free_count")
        if (not owned or int(owned[1], 16) != base or int(owned[2], 16) != gib << 30 or
                not (4 << 30) <= base < end <= (1 << 39) or
                any(v != gib << 30 for v in [end - base, read("_mem_size", 8), read("_max_mem", 8)]) or
                not 0 < free <= pages <= gib << 18 or pages <= (gib - 1) << 18):
            raise ValueError("EFI window, XNU pages or memory size disagree")
        buf = console(read, monitor)
        startup = re.search(rb"M4 CPU startup: registered=(\d+) available=(\d+) polls=(\d+)", buf)
        if startup:
            log.extend(b"\n" + startup[0])
        for message in (*NATIVE_MESSAGES, b"loaded external trust cache module: 0",
                        b"attempting to load /sbin/launchd", f"bound work: {n}/{n}".encode()):
            if message not in buf:
                raise ValueError(f"missing kernel message {message!r}")
        log.extend(f"\nQMP POST=passed AMFI=1 Sandbox=1 md0=readonly bad_hash=0 panic=0\n"
                   f"QMP RAM=[{base:#x},{end:#x}) pages={pages} free={free}\n"
                   f"QMP EL0t PID=1 cpus={n} pagesize=4096 MiB={gib << 10} reaped={n} exit=42 signal=0\n".encode())
        return True


def result_rows(screen):
    kind, dimensions, maximum, pixels = screen.read_bytes().split(b"\n", 3)
    width, height = map(int, dimensions.split())
    tail = width * 3 * (5 * 16 + height % 16)
    if (kind != b"P6" or maximum != b"255" or len(pixels) != width * height * 3 or
            tail > len(pixels) or not any(pixels[-tail:])):
        raise ValueError("missing M4 console report")
    return dimensions, pixels[-tail:]


class Hold:
    """Compare a boot without a debugger to the report just verified at EL0."""
    def __init__(self, p, bounds, screen, seconds):
        self.p, self.bounds, self.screen, self.seconds = p, bounds, screen, seconds
        self.reference = result_rows(LOGS / "m4f-1.ppm")

    def observe(self, request, monitor, read, log, symbols, deadline, sample):
        while time.monotonic() < deadline:
            if read("_debugger_panic_str", 8):
                raise RuntimeError("panic during uninterrupted boot")
            if read("_surface_m4_stage") == 4:
                request("screendump", filename=str(self.screen))
                if result_rows(self.screen) == self.reference:
                    break
            time.sleep(0.15)
        else:
            raise TimeoutError("no matching M4 report")
        start = time.monotonic()
        previous = read("_armcpu_timer_interrupts", 8)
        for elapsed in (1, self.seconds // 2, self.seconds):
            time.sleep(max(0, start + elapsed - time.monotonic()))
            check_native_state(read, self.bounds, sample, modules=1, cpus=len(self.p.cores))
            ticks = read("_armcpu_timer_interrupts", 8)
            if (not request("query-status")["running"] or ticks <= previous or
                    read("_cs_validate_page_bad_hash", 8) or read("_surface_m4_stage") != 4):
                raise ValueError("unexpected state while displaying the report")
            request("screendump", filename=str(self.screen))
            if result_rows(self.screen) != self.reference:
                raise ValueError("changed report")
            log.extend(f"\nQMP no_debugger=1 elapsed={elapsed}s timer_irqs={ticks} panic=0 report_match=1\n".encode())
            previous = ticks
        check_cpus(read, symbols, len(self.p.cores), log)
        return True


def prepare(menu, case, p, record):
    if not p:
        for name in ("checkpoint.macho.adt", "m3.kc.adt"):
            path = menu / name
            path.write_bytes(virt_adt(path.read_bytes()))
        return
    path = menu / ("m4.kc" + p.suffix)
    seed = parse_adt(path.read_bytes())["children"]["chosen"]["props"]["random-seed"]
    path.write_bytes(tree(p, record, virt=True, seed=seed))
    check_tree(path.read_bytes(), p, record, virt=True)
    config = menu / "unixnu.toml"
    if case == "bad-args":
        config.write_bytes(media.CONFIG.replace(p.args.encode(), p.args.replace("cpus=2", "cpus=3").encode()))
    elif case == "no-initrd":
        config.write_bytes(media.CONFIG.replace(b'initrd = "m4.img"\n', b"", 1))
    elif case == "swap-tree":
        shutil.copyfile(menu / "m4.kc.b.adt", path)
    elif case == "wrong-window":
        shutil.copyfile(menu / "m4.kc.e.adt", path)
    elif case == "missing-tree":
        path.unlink()
    elif case in ("bad-disk", "bad-module", "bad-kernel"):
        name = {"bad-disk": "m4.img", "bad-module": "m4.kc.trustcache", "bad-kernel": "m4.kc"}[case]
        with (menu / name).open("r+b") as out:
            out.seek(-1, 2)
            last = out.read(1)[0]
            out.seek(-1, 2)
            out.write(bytes([last ^ 1]))


def run(args, case, inputs, name):
    previous, symbols, bounds, sample, record = inputs
    start = time.monotonic()
    deadline = start + args.timeout
    log = bytearray()
    screen = LOGS / (name + ".ppm")
    selected = "m4a" if case in REFUSALS else "m4f" if case == "hold" else case
    p = PROFILES_BY_ID.get(selected)
    n, gib = (len(p.cores), p.gib) if p else (1, 4)
    memory = 4096 if case == "low-ram" else (gib + 4) * 1024
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        copy = work / "test"
        shutil.copytree(media.OUTPUT, copy)
        prepare(copy / media.MENU, case, p, record)
        sock, debug = work / "qmp.sock", work / "stop.sock"
        cmd = [args.qemu, "-M", f"virt,gic-version={4 if p else 3},virtualization=on",
               "-cpu", "max,cntfrq=19200000", "-smp", str(n), "-accel", "tcg", "-m", str(memory),
               "-L", args.firmware.parent, "-bios", args.firmware, "-nodefaults", "-no-reboot",
               "-no-shutdown", "-display", "none", "-serial", "stdio", "-monitor", "none", "-nic", "none",
               "-device", "ramfb", "-drive", f"if=none,id=test,format=raw,readonly=on,file=fat:ro:{copy}",
               "-device", "virtio-blk-pci,drive=test", "-qmp", f"unix:{sock},server=on,wait=off"]
        observer = None
        if case == "hold":
            observer = Hold(p, bounds, screen, args.hold)
        elif case == "m3" or case in PROFILES_BY_ID:
            root = WORK if p else media.m3.WORK
            table = sp.check_output(["xcrun", "nm", root / "launchd"], text=True)
            pc = int(re.search(r"^([a-f0-9]+) . _finish$", table, re.M)[1], 16)
            if p:
                observer = Result(p, pc, bounds, screen)
            else:
                _, symbols, bounds, sample, _ = previous
                observer = m3test.Result(pc, bounds, screen)
            cmd += ["-S", "-gdb", f"unix:{debug},server=on,wait=off"]
        key = str(4 + PROFILES.index(p) if p else int(selected[1])).encode() if case != "m1" else None
        end = b"Surface Probe M1 v1.3" if case == "m1" else b"before EBS EL2"
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as client, sp.Popen(
                cmd, stdin=sp.PIPE, stdout=sp.PIPE, stderr=sp.STDOUT) as proc:
            try:
                if observer and case != "hold":
                    stop_before_userspace(client, debug, pc, proc, deadline)
                while time.monotonic() < deadline:
                    if not select.select([proc.stdout], [], [], 0.5)[0]:
                        continue
                    chunk = os.read(proc.stdout.fileno(), 65536)
                    if not chunk:
                        break
                    log.extend(chunk)
                    if key and b"menu: shown 9 entries" in log:
                        proc.stdin.write(key)
                        proc.stdin.flush()
                        key = None
                    if b"firmware retained" in log or end in log:
                        break
                if (b"menu: shown 9 entries, default 0 'm1'" not in log or
                        f"boot: entry '{selected}'".encode() not in log):
                    raise ValueError("wrong menu selection")
                if case in REFUSALS:
                    if b"before EBS" in log or REFUSALS[case] not in log or b"firmware retained" not in log:
                        raise ValueError("expected refusal before exiting boot services")
                elif case == "m1":
                    if end not in log or b"before EBS" in log:
                        raise ValueError("expected M1 after timeout")
                elif case == "m2":
                    if b"SURFACE-M2 " + end not in log or not observe(
                            sock, log, previous[0], deadline, goal="checkpoint", screenshot=screen):
                        raise ValueError("M2 checkpoint not reached")
                else:
                    marker = b"SURFACE-M4 " if p else b"SURFACE-M3 "
                    if marker + end not in log or marker + b"read-only md0" not in log or not observe(
                            sock, log, symbols, deadline, sample=sample, kc_test=observer):
                        raise ValueError("PID 1 report not reached")
            finally:
                proc.terminate()
                try:
                    proc.wait(5)
                except sp.TimeoutExpired:
                    proc.kill()
                    proc.wait()
                clean = re.sub(rb"\033\[[0-9;=?]*[a-zA-Z]", b"", log).replace(b"\r", b"")
                (LOGS / (name + ".log")).write_bytes(clean)
    print(f"PASS {name} in {time.monotonic()-start:.1f}s", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--case", choices=("all", *CASES), default="all")
    parser.add_argument("--repeat", type=int, default=1)
    parser.add_argument("--timeout", type=int, default=90)
    parser.add_argument("--hold", type=int, default=0, metavar="SECONDS",
                        help="also boot M4-F without a debugger and watch the report for at least 60 s")
    args = parser.parse_args()
    if args.hold and (args.case not in ("m4f", "all") or args.hold < 60):
        parser.error("--hold needs M4-F and an interval of at least 60 seconds")
    if args.repeat < 1 or args.timeout < 1:
        parser.error("repeat and timeout must be positive")
    LOGS.mkdir(exist_ok=True)
    inputs = media.inputs()
    media.verify(media.OUTPUT, inputs[-1])
    for case in CASES if args.case == "all" else (args.case,):
        for i in range(args.repeat if case in PROFILES_BY_ID else 1):
            run(args, case, inputs, f"{case}-{i+1}" if case in PROFILES_BY_ID else case)
        if case == "m4f" and args.hold:
            run(args, "hold", inputs, "hold")
    media.verify(media.OUTPUT, inputs[-1])
