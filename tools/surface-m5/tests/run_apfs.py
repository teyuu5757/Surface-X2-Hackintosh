#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Observe root discovery in TCG with the offline system image exposed read-only."""
import argparse
import os
from pathlib import Path
import re
import select
import subprocess as sp
import tempfile
import time

from run_qemu import command, console, observe
from virt_apfs import KERNEL, WORK, kc, stage, profile_dir


def aes_status(bootlog):
    if b"Surface M5 AES-CBC 128/192/256 self-test passed" not in bootlog:
        return "unconfirmed"
    if b"Surface M5 AES hardware-key request unsupported" in bootlog:
        return "hardware-key-unsupported"
    return "self-tested"


def aes_compat_status(bootlog):
    # Registration does not establish correct keys, nonce completion or
    # userspace progress. Record known failure signatures separately.
    if b"Failed to derive xART key" in bootlog:
        return "xart-failed"
    if re.search(rb"AppleImage4[^\n]*encryption failed", bootlog, re.I):
        return "image4-failed"
    if b"[x1e-aes] X1ESoftwareAES registered (AES-CBC + selector 2212)" in bootlog:
        return "registered-synthetic"
    return "unconfirmed"


def confirmed_services(bootlog):
    return (b"AppleCredentialManager: start: started KE[1] (ready=YES) -> true." in bootlog and
            re.search(rb"AMFI: finished: 1 1\b", bootlog) is not None)


def confirmed_group(device, root_stage, roles, bootlog):
    if not re.fullmatch(rb"disk[0-9]+s[0-9]+", device) or root_stage != 2 or roles != 3:
        return False
    markers = (
        b"Surface M5 APFS read-only root stage=2",
        b"Surface M5 APFS volume roles=3",
        b"Surface M5 APFS /System/Volumes/Preboot read-only error=0",
        b"Surface M5 APFS /System/Volumes/Data read-only error=0",
        device + b" successfully validated on-disk root hash",
        device + b" Rooting from snapshot",
        device + b" ROSV: apfs mounted RO",
        b"1(launchd)",
    )
    # IOMedia can log another disk between the root name and ", major".
    # Permit that observed interleaving while keeping disk3s1 distinct
    # from disk3s10. Require APFS to identify the same device above.
    root = rb"BSD root: " + device + rb"(?=\b|identified disk[0-9]+s[0-9]+\b)"
    return (all(marker in bootlog for marker in markers) and b"M4 incomplete startup" not in bootlog and
            re.search(root, bootlog) is not None)


class Root:
    def __init__(self, seconds, probe, compat=False):
        self.seconds = seconds
        self.probe = probe
        self.compat = compat
        self.base = profile_dir(probe, compat)

    def observe(self, request, monitor, read, log, symbols, deadline, sample):
        end = 0
        while time.monotonic() < deadline:
            if read("_debugger_panic_str", 8):
                # Allow the framebuffer to finish printing the actual panic.
                time.sleep(min(3, max(0, deadline - time.monotonic())))
                break
            if read("_rootvnode", 8):
                if not end:
                    end = time.monotonic() + self.seconds
                if time.monotonic() > end:
                    break
            time.sleep(0.4)
        request("stop")
        request("screendump", filename=str(self.base / "boot.ppm"))
        device = read("_rootdevice", 8).to_bytes(8, "little").split(b"\0")[0]
        if not re.fullmatch(rb"[a-z0-9]*", device):
            device = b"unknown"
        panic = bool(read("_debugger_panic_str", 8))
        mounted = bool(read("_rootvnode", 8))
        bootlog = console(read, monitor)
        for line in bootlog.splitlines():
            if b"sc: launchd " in line:
                line = line.split(b" a0 ", 1)[0]
            if re.search(rb"(?i)apfs|waiting for root|USB|SCSI|BSD root|mountroot|panic\(|launchd|trust cache|Rooting|disk\d|libignition|dyld|WindowServer|AMFI|initproc|cryptex|Surface M5 AES|x1e-aes|xART|AppleImage4|IOAES|AKSKernelServices|AppleCredentialManager", line):
                log.extend(b"\n" + re.sub(rb"(?i)[0-9a-f]{8}-[0-9a-f-]{27,}", b"[volume]", line[:250]))
        root_stage = read("_surface_m5_apfs_stage")
        roles = read("_surface_m5_mounts")
        ready = confirmed_services(bootlog)
        summary = (f"root={device.decode()} mounted={mounted} stage={root_stage} roles={roles} services={ready} "
                   f"panic={panic} cpus={read('_processor_avail_count')} procs={read('_nprocs')}")
        if self.probe:
            summary += " aes=" + aes_status(bootlog)
        elif self.compat:
            summary += " aes_compat=" + aes_compat_status(bootlog)
        log.extend(b"\n" + summary.encode() + b"\n")
        print(summary)
        return (end and time.monotonic() >= end and not panic and mounted and ready and
                (not self.probe or aes_status(bootlog) == "self-tested") and
                (not self.compat or aes_compat_status(bootlog) == "registered-synthetic") and
                read("_processor_avail_count") == 12 and read("_cs_validate_page_bad_hash", 8) == 0 and
                confirmed_group(device, root_stage, roles, bootlog))


def run(cfg):
    base = profile_dir(cfg.aes_probe, cfg.aes_compat)
    if cfg.aes_compat and cfg.clone:
        raise ValueError("AES compatibility profile requires a read-only image")
    symbols = kc.check_surface_kernel(KERNEL)
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        esp = root / "esp"
        stage(esp, cfg.image, cfg.metadata, cfg.aes_probe, cfg.aes_compat)
        qmp = root / "qmp"
        cmd = command(cfg, esp, cfg.image.resolve(), qmp, "apfs")
        if cfg.clone:
            disk = root / "disposable.img"
            sp.run(["/bin/cp", "-c", cfg.image.resolve(), disk], check=True)
            if disk.samefile(cfg.image) or disk.is_symlink() or not disk.is_file():
                raise ValueError("missing disposable clone")
            original = f"if=none,id=data,format=raw,readonly=on,file={cfg.image.resolve()}"
            cmd[cmd.index(original)] = f"if=none,id=data,format=raw,file={disk}"
        log = bytearray()
        deadline = time.monotonic() + cfg.timeout
        with sp.Popen(cmd, stdin=sp.PIPE, stdout=sp.PIPE, stderr=sp.STDOUT) as p:
            try:
                sent = False
                while time.monotonic() < deadline:
                    if not select.select([p.stdout], [], [], 0.5)[0]:
                        continue
                    data = os.read(p.stdout.fileno(), 65536)
                    if not data:
                        break
                    log.extend(data)
                    if not sent and b"menu: shown 1 entries" in log:
                        p.stdin.write(b"1")
                        p.stdin.flush()
                        sent = True
                    if b"before EBS EL2" in log or b"firmware retained" in log:
                        break
                if (b"SURFACE-M5 VIRT APFS before EBS EL2" not in log or b"rd=md0" in log or
                        b"boot: entry 'm5'" not in log):
                    raise ValueError("unexpected handoff")
                return observe(qmp, log, symbols, deadline, kc_test=Root(cfg.seconds, cfg.aes_probe, cfg.aes_compat))
            finally:
                p.terminate()
                try:
                    p.wait(5)
                except sp.TimeoutExpired:
                    p.kill()
                    p.wait()
                (base / "boot.log").write_bytes(re.sub(rb"\033\[[0-9;=?]*[a-zA-Z]", b"", log).replace(b"\r", b""))


if __name__ == "__main__":
    cfg = argparse.ArgumentParser(description=__doc__)
    cfg.add_argument("firmware", type=Path)
    cfg.add_argument("image", type=Path)
    cfg.add_argument("--metadata", type=Path, default=WORK / "system")
    cfg.add_argument("--qemu", default="qemu-system-aarch64")
    cfg.add_argument("--timeout", type=int, default=90)
    cfg.add_argument("--seconds", type=int, default=8, choices=range(1, 301), metavar="SEC")
    cfg.add_argument("--clone", action="store_true", help="Allow guest writes only to a temporary APFS clone")
    group = cfg.add_mutually_exclusive_group()
    group.add_argument("--aes-probe", action="store_true", help="QEMU-only software AES probe, may panic")
    group.add_argument("--aes-compat", action="store_true", help="QEMU-only upstream AES; read-only test image")
    os.umask(0o077)
    if not run(cfg.parse_args()):
        raise SystemExit("APFS boot not confirmed")
    print("APFS root detected in TCG")
