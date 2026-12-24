#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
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

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "surface-m5/tests"))
import run_qemu


def check(options, case):
    with tempfile.TemporaryDirectory() as temp:
        tmp = Path(temp)
        esp = tmp / "esp"
        shutil.copytree(options.esp, esp)
        cmd = run_qemu.command(options, esp, None, tmp / "qmp", "no-controller")
        if case == "stale":
            shutil.copyfile(options.old_kc, esp / "EFI/UniXNU/m5.kc")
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
                    if not sent and b"menu: shown 1 entries" in log:
                        if case == "stale":
                            proc.stdin.write(b"1")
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
        assert sent and b"boot: entry 'm5'" in log, case
        if case == "stale":
            assert b"firmware retained" in log and b"before EBS" not in log
            assert b"SURFACE-M6.6 EFI" not in log
        else:
            assert b"menu: timeout, booting default" in log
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
