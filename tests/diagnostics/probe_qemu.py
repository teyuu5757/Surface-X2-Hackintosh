#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Boot only the artifact on a temporary read-only FAT volume. No host drives."""
import argparse
import os
from pathlib import Path
import re
import select
import shutil
import subprocess
import tempfile
import time

BUILD = Path(__file__).resolve().parents[2] / "build/surface-probe"
EFI = Path("EFI/BOOT/BOOTAA64.EFI")


def run(args, level, media):
    machine = "virt,gic-version=3,virtualization=" + ("on" if level == 2 else "off")
    cmd = [args.qemu, "-L", str(args.firmware.parent), "-bios", str(args.firmware),
           "-M", machine, "-cpu", "cortex-a57" if args.novhe else "max", "-smp", "4", "-m", "1024", "-accel", "tcg",
           "-nodefaults", "-no-reboot", "-display", "none", "-serial", "stdio",
           "-monitor", "none", "-nic", "none", "-drive",
           f"if=none,id=media,format=raw,readonly=on,file=fat:ro:{media}",
           "-device", "virtio-blk-pci,drive=media"]
    if level == 2:
        cmd += ["-device", "ramfb"]
    raw = bytearray()
    start = time.monotonic()
    steps = b"nnnpq"
    sent = 0
    with subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT) as proc:
        try:
            while time.monotonic() - start < (210 if args.automatic else 60):
                if not select.select([proc.stdout], [], [], 1)[0]:
                    continue
                chunk = os.read(proc.stdout.fileno(), 65536)
                if not chunk:
                    break
                raw.extend(chunk)
                if not args.automatic and sent < len(steps) and raw.count(b"exit ~120s") > sent:
                    proc.stdin.write(steps[sent:sent+1])
                    proc.stdin.flush()
                    sent += 1
                if b"Returning to firmware" in raw and b"Please select boot device" in raw:
                    break
        finally:
            proc.terminate()
            try:
                proc.wait(5)
            except subprocess.TimeoutExpired:
                proc.kill()
            log = re.sub(rb"\033\[[0-9;=?]*[a-zA-Z]", b"", raw).replace(b"\r", b"")
            path = args.build / f"qemu-el{level}{'-novhe' if args.novhe else ''}{'-auto' if args.automatic else ''}.log"
            path.write_bytes(log)
    version = b"1.3" if args.vhe else b"1.2"
    pages = re.findall(rb"Surface Probe M1 v" + re.escape(version) + rb" +([1-4])/4", log)
    if args.vhe:
        expected_vh = b"VH=0" if args.novhe else b"VH=1"
        hcr = b"HCR_EL2 0x" if level == 2 else b"HCR_EL2 unavailable outside EL2"
        if not all(t in log for t in (b"ID_AA64MMFR1_EL1", expected_vh, hcr, b"GIC=")):
            raise SystemExit(f"unexpected VHE or HCR report, see {path}")
    expected = b"12341234" if args.automatic else b"12343"
    if b"".join(pages) != expected:
        raise SystemExit(f"unexpected pages {pages}, see {path}")
    for token in (f"CurrentEL = EL{level}".encode(), b"CNTFRQ_EL0 ",
                  b"32-bit geometry fits" if level == 2 else b"GOP mode unavailable",
                  b"1  0x", b"XSDT", b"rejected 0", b"Enabled GICC MPIDRs  count 4",
                  b"GICR per CPU", b"GTDT GSIV", b"MCFG segments 1", b"Returning to firmware",
                  b"Please select boot device"):
        if token not in log:
            raise SystemExit(f"missing {token!r}, see {path}")
    print(f"PASS EL{level}, {expected.decode()} and firmware menu in {time.monotonic()-start:.1f}s")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path, help="edk2-aarch64-code.fd from QEMU")
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--el", type=int, choices=[1, 2])
    parser.add_argument("--automatic", action="store_true", help="send no keys, wait for timeout")
    parser.add_argument("--vhe", action="store_true", help="test the separate M1 v1.3 build")
    parser.add_argument("--novhe", action="store_true", help="use Cortex-A57 with --vhe")
    args = parser.parse_args()
    if args.novhe and not args.vhe:
        parser.error("--novhe needs --vhe")
    args.build = BUILD / "v1.3" if args.vhe else BUILD
    with tempfile.TemporaryDirectory() as directory:
        target = Path(directory) / EFI
        target.parent.mkdir(parents=True)
        shutil.copyfile(args.build / "usb" / EFI, target)
        for level in ([args.el] if args.el else [1, 2]):
            run(args, level, directory)
