#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Exercise DarwinEnter with the Surface's measured HCR, without firmware or disks."""
import argparse
import os
from pathlib import Path
import select
import subprocess as sp
import tempfile
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
PIN = "5243c68ec332a227fe3680cd5da6d5a0e127035c"
START = b"M2-SWITCH EL2 HCR=0x88000010 E2H=0 TGE=1 VM=0"
DONE = b"M2-SWITCH EL2h E2H=1 TGE=1 VM=0 MMU off x0 preserved PASS"


def build(work):
    source = ROOT / "refs/UniXNU_DarwinBoot"
    driver = Path("DarwinBootPkg/Driver")
    archive = sp.check_output(["git", "-C", source, "archive", PIN, driver])
    sp.run(["tar", "-xf", "-", "-C", work], input=archive, check=True)
    patches = ROOT / "boot/patches"
    for patch in [*sorted(patches.glob("darwinboot-*.patch")), patches / "surface-handoff/0001-single-cpu-handoff.patch"]:
        sp.run(["patch", "-s", "-F", "0", "-p1"], cwd=work, input=patch.read_bytes(), check=True)
    # EDK2's ASM_FUNC provides the label. Keep the actual instructions intact.
    (work / "AsmMacroLib.h").write_text("#define ASM_FUNC(name) .global name ; name:\n")
    cc = [os.getenv("CLANG", "clang"), "-target", "aarch64-none-elf", "-I", work, "-c"]
    sp.run([*cc, work / driver / "Entry.S", "-o", work / "driver.o"], check=True)
    sp.run([*cc, HERE / "vhe_switch.S", "-o", work / "test.o"], check=True)
    image = work / "vhe.bin"
    sp.run([os.getenv("LD_LLD", "ld.lld"), "-Ttext=0x40080000", "-e", "_start", "--oformat=binary",
            work / "test.o", work / "driver.o", "-o", image], check=True)
    return image


def run(qemu, image, cpu):
    cmd = [qemu, "-M", "virt,virtualization=on,gic-version=3", "-cpu", cpu, "-accel", "tcg",
           "-smp", "1", "-m", "128", "-nodefaults", "-serial", "stdio", "-display", "none",
           "-monitor", "none", "-nic", "none", "-kernel", image]
    data = bytearray()
    deadline = time.monotonic() + 6
    with sp.Popen(cmd, stdin=sp.DEVNULL, stdout=sp.PIPE, stderr=sp.STDOUT) as proc:
        try:
            while time.monotonic() < deadline:
                if not select.select([proc.stdout], [], [], 0.2)[0]:
                    continue
                chunk = os.read(proc.stdout.fileno(), 4096)
                if not chunk:
                    break
                data.extend(chunk)
                if DONE in data or b"FAIL" in data:
                    break
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=2)
            except sp.TimeoutExpired:
                proc.kill()
                proc.wait()
    if START not in data or DONE not in data or data.index(START) > data.index(DONE) or b"FAIL" in data:
        raise SystemExit(f"{cpu}: transition failed, {data[-400:]!r}")
    print(cpu, data.decode(errors="replace").strip().replace("\n", "  "))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--cpu", action="append", help="QEMU CPU model, repeatable (default max)")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        image = build(Path(tmp))
        for cpu in args.cpu or ["max"]:
            run(args.qemu, image, cpu)
