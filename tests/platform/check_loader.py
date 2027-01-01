#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Exercise the M6.1 EFI loader in QEMU. Stop at the pre-EBS marker."""
import argparse
import os
from pathlib import Path
import select
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "system"))
import run_qemu


def check(options, case):
    with tempfile.TemporaryDirectory() as temp:
        tmp = Path(temp)
        esp = tmp / "esp"
        shutil.copytree(options.esp, esp)
        folder = esp / "EFI/UniXNU"
        dual = (folder / "r8.kc").is_file()
        recovery = case.startswith("recovery")
        reject = case in ("stale", "recovery-corrupt", "recovery-tree")
        cmd = run_qemu.command(options, esp, None, tmp / "qmp", "no-controller")
        if case == "stale":
            shutil.copyfile(options.old_kc, esp / "EFI/UniXNU/m5.kc")
        if recovery:
            # The secondary entry must be independent of the primary KC.
            (folder / "m5.kc").unlink()
            if reject:
                with (folder / ("r8.kc.adt" if case == "recovery-tree" else "r8.kc")).open("r+b") as file:
                    file.seek(-1, os.SEEK_END)
                    value = file.read(1)[0]
                    file.seek(-1, os.SEEK_END)
                    file.write(bytes([value ^ 1]))
        log = bytearray()
        sent = False
        with subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT) as proc:
            try:
                deadline = time.monotonic() + 60
                while time.monotonic() < deadline:
                    if not select.select([proc.stdout], [], [], 0.4)[0]:
                        continue
                    data = os.read(proc.stdout.fileno(), 65536)
                    if not data:
                        break
                    log.extend(data)
                    if not sent and f"menu: shown {2 if dual else 1} entries".encode() in log:
                        if recovery or case == "stale":
                            proc.stdin.write(b"2" if recovery else b"1")
                            proc.stdin.flush()
                        sent = True
                    if b"before EBS EL2" in log or b"firmware retained" in log:
                        break
            finally:
                proc.terminate()
                try:
                    proc.wait(5)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
        assert sent and (b"boot: entry 'r8'" if recovery else b"boot: entry 'm5'") in log, case
        if reject:
            assert b"firmware retained" in log and b"before EBS" not in log
            assert b"SURFACE-M6.6 EFI" not in log
        else:
            if not recovery:
                assert b"menu: timeout, booting default" in log
            assert (b"M7 r8 recovery kernel and tree verified" in log) == recovery
            assert b"SURFACE-M5 APFS before EBS EL2" in log and b"firmware retained" not in log
            assert b"surface-m6 tablet board=0 pci=0" in log.lower()
            assert b"SURFACE-M6.6 EFI result=1 " in log and b" file=2 " in log
            assert b"surface-m6.1 sam evidence=40 raw=0 subr=0 proof=0 reject=0" in log.lower()
        print("PASS", case, flush=True)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("esp", "old_kc", "qemu", "firmware"):
        p.add_argument(name, type=Path)
    args = p.parse_args()
    for scenario in ("absent", "stale"):
        check(args, scenario)
    if (args.esp / "EFI/UniXNU/r8.kc").is_file():
        for scenario in ("recovery", "recovery-corrupt", "recovery-tree"):
            check(args, scenario)
