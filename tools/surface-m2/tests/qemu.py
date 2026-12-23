#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run actual UniXNU + Surface DarwinBoot on an ephemeral read-only virt disk."""
import argparse
import os
from pathlib import Path
import re
import secrets
import select
import shutil
import socket
import struct
import subprocess as sp
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
BUILD = ROOT / "build/surface-m2"
sys.path.insert(0, str(ROOT / "tools/stage1-kernel"))
from surface_m2 import COUNTER, OUTPUT, build_surface_adt, check_surface_adt
from verify_stage1 import check_surface_kernel, parse_adt


def macho(work, el, data):
    defines = []
    for key in ("dram-base", "dram-size"):
        needle = key.encode().ljust(32, b"\0") + struct.pack("<I", 8)
        if data.count(needle) != 1:
            raise ValueError(key)
        offset = data.index(needle) + len(needle)
        defines.append(f"-D{key.upper().replace('-', '_')}_OFFSET={offset}")
    obj, flat = work / "entry.o", work / "entry.bin"
    sp.run([os.getenv("CLANG", "clang"), "-target", "aarch64-none-elf", f"-DTEST_EL={el}", *defines, "-c", HERE / "entry.S", "-o", obj], check=True)
    sp.run([os.getenv("LD_LLD", "ld.lld"), "--image-base=0", "-Ttext=0", "-e", "_start", "--oformat=binary", obj, "-o", flat], check=True)
    code = flat.read_bytes()
    # Same 16 KiB bias in a 2 MiB block as the repository's k27 link address.
    base = 0xfffffff007004000
    head = struct.pack("<8I", 0xfeedfacf, 0x100000c, 0, 2, 2, 72+288, 0, 0)
    segment = struct.pack("<II16s4Q4I", 0x19, 72, b"__TEXT", base, len(code), 4096, len(code), 5, 5, 0, 0)
    thread = struct.pack("<4I", 5, 288, 6, 68) + bytes(256) + struct.pack("<QQ", base, 0)
    return (head + segment + thread).ljust(4096, b"\0") + code


REFUSALS = {
    "refuse": b"unsupported inputs or exception level",
    "mismatch": b"unsupported inputs or exception level",
    "novhe": b"unsupported inputs or exception level",
    "stale": b"boot refused: Compromised Data",
    "small": b"boot refused: Out of Resources",
}

ROOT_REFUSALS = {
    "root-invalid": b"unsupported inputs or exception level",
    "root-stale": b"boot refused: Compromised Data",
    "root-disabled": b"unsupported inputs or exception level",
}

LINKED = {
    "full": "EL2t through arm_vm_init only",
    "crypto": "POST, provider, PRNG and VM random contexts only",
    "timer": "provider plus ArmCpu timer IRQ and end of dispatch only",
    "pthread": "provider, timer dispatch and BSD pthread initialization only",
    "root-search": "through IOFindBSDRoot device search only, no mount required",
    "root-mount": "read-only md0, root vnode and cross-page VFS file read only",
}


def run(args, case):
    el = 1 if case == "el1" else 2
    negative = case in REFUSALS or case in ROOT_REFUSALS
    root = case == "root-mount" or case in ROOT_REFUSALS
    sample = None
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        media = work / "media"
        boot = media / "EFI/BOOT"
        menu = media / "EFI/UniXNU"
        boot.mkdir(parents=True)
        menu.mkdir()
        efi = args.root_efi if root and case != "root-disabled" else args.efi
        shutil.copyfile(efi / "UniXNU.efi", boot / "BOOTAA64.EFI")
        shutil.copyfile(efi / "DarwinBoot.efi", menu / "DarwinBoot.efi")
        data = OUTPUT.read_bytes()
        check_surface_adt(data, parse_adt)
        if case in LINKED:
            from k27_full import observe, virt_adt
            provider = case != "full"
            kernel = BUILD / "kernel-surface-crypto.macho" if provider else OUTPUT.with_suffix("")
            pthread = case in ("pthread", "root-search")
            if pthread:
                kernel = BUILD / "kernel-surface-pthread.macho"
            if root:
                kernel = BUILD / "kernel-surface-root.macho"
            symbols = check_surface_kernel(kernel, require_corecrypto=provider, require_pthread=pthread,
                                           require_root=root)
            # Generate a fresh seed for each verification boot. The original
            # canonical tree is checked above and never modified on disk.
            data = virt_adt(build_surface_adt() if provider else data, ramdisk=root)
        if root:
            from k27_full import build_test_disk, virt_adt
            if negative:
                data = virt_adt(build_surface_adt(), ramdisk=True)
            sample = secrets.randbelow((1 << 64) - 1) + 1
            disk = bytearray(build_test_disk(sample))
            if case == "root-invalid":
                disk[32] = 1  # misaligned second file
            if case == "root-stale":
                offset = data.index(b"RAMDisk".ljust(32, b"\0")) + 36
                data = data[:offset] + struct.pack("<Q", 1 << 32) + data[offset + 8:]
            (menu / "probe.img").write_bytes(disk)
        if case == "stale":
            offset = data.index(b"dram-base".ljust(32, b"\0")) + 36
            data = data[:offset] + struct.pack("<Q", 1 << 32) + data[offset+8:]
        (menu / "test.macho.adt").write_bytes(data)
        if case in LINKED:
            shutil.copyfile(kernel, menu / "test.macho")
        elif case == "k27":
            from k27_cold import build
            from verify_stage1 import check_macho
            cold = build(work, BUILD / "kernel-el2/xnu")
            check_macho(cold)
            shutil.copyfile(cold, menu / "test.macho")
        else:
            (menu / "test.macho").write_bytes(macho(work, el, data))
        option = "-v cpus=1 sheng-smp=0"
        if case != "refuse":
            option += f" surface-m2={1 if case == 'mismatch' else el}"
        if root and case != "root-disabled":
            option += " rd=md0"
        initrd = 'initrd = "probe.img"\n' if root else ""
        (menu / "unixnu.toml").write_text(f'''version = 1
[boot]
timeout = 1
fallback_timeout = 1
default = "handoff"
[ui]
console = "text"
title = "M2 QEMU fixture"
[[driver]]
path = "DarwinBoot.efi"
connect = false
enabled = true
[[entry]]
id = "handoff"
title = "QEMU test {case}"
type = "xnu"
path = "test.macho"
{initrd}args = "{option}"
enabled = true
''')
        machine = "virt,gic-version=3,virtualization=" + ("on" if el == 2 else "off")
        cpu = "cortex-a57" if case == "novhe" else "max"
        if case in LINKED:
            cpu += f",cntfrq={COUNTER}"
        cmd = [args.qemu, "-M", machine, "-cpu", cpu, "-smp", "1", "-accel", "tcg",
               "-m", "4096" if case == "small" else "8192", "-L", str(args.firmware.parent), "-bios", str(args.firmware),
               "-nodefaults", "-no-reboot", "-display", "none", "-serial", "stdio", "-monitor", "none",
               "-nic", "none", "-device", "ramfb", "-drive", f"if=none,id=test,format=raw,readonly=on,file=fat:ro:{media}",
               "-device", "virtio-blk-pci,drive=test"]
        wanted = [{**REFUSALS, **ROOT_REFUSALS}[case], b"firmware retained"] if negative else [
            f"SURFACE-M2 before EBS EL{el}".encode(), b"M2-TEST after EBS: Mach-O entry",
            (b"M2-TEST EL2h VHE" if el == 2 else b"M2-TEST EL1") + b", MMU off, boot_args v2, ADT and 4 GiB OK",
            b"M2-TEST GOP marker OK", b"M2-TEST GICv3 " + (b"CNTHP IRQ 26 PASS" if el == 2 else b"CNTV IRQ 27 PASS")]
        if case == "novhe":
            wanted.insert(0, b"entry EL2 VH=0")
        if case == "k27":
            wanted = [b"SURFACE-M2 before EBS EL2",
                      b"M2-K27 EL2t MMU ON 4K TTBR1 high VA boot_args SP0 IRQ26 ERET PASS (arm_init stub)"]
        if case in LINKED:
            sock = work / "qmp.sock"
            cmd.extend(["-qmp", f"unix:{sock},server=on,wait=off"])
            if provider:
                # Preserve counters even if a later subsystem requests shutdown.
                cmd.append("-no-shutdown")
            wanted = [b"SURFACE-M2 before EBS EL2"]
            if root:
                wanted.insert(0, b"SURFACE-M2 root fixture md0 pa=")
                debug = work / "stop.sock"
                cmd.extend(["-S", "-gdb", f"unix:{debug},server=on,wait=off"])
        observed = False
        start = time.monotonic()
        log = bytearray()
        with sp.Popen(cmd, stdin=sp.DEVNULL, stdout=sp.PIPE, stderr=sp.STDOUT) as proc:
            client = None
            try:
                if case == "root-mount":
                    from k27_full import stop_before_userspace
                    client = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                    stop_before_userspace(client, debug, symbols["_bsd_utaskbootstrap"], proc, start + args.timeout)
                while time.monotonic() - start < args.timeout:
                    if not select.select([proc.stdout], [], [], 1)[0]:
                        continue
                    chunk = os.read(proc.stdout.fileno(), 65536)
                    if not chunk:
                        break
                    log.extend(chunk)
                    if wanted[-1] in log or b"M2-TEST FAIL" in log or b"returned Unsupported" in log:
                        break
                if case in LINKED and wanted[-1] in log:
                    observed = observe(sock, log, symbols, start + args.timeout, case, sample)
            finally:
                proc.terminate()
                if client is not None:
                    client.close()
                try:
                    proc.wait(5)
                except sp.TimeoutExpired:
                    proc.kill()
                    proc.wait()
        clean = re.sub(rb"\033\[[0-9;=?]*[a-zA-Z]", b"", log).replace(b"\r", b"")
        path = BUILD / f"qemu-{case}.log"
        path.write_bytes(clean)
        ok = all(t in clean for t in wanted) and b"M2-TEST FAIL" not in clean
        if negative:
            ok = ok and b"before EBS" not in clean and b"M2-TEST" not in clean
        if case in LINKED:
            ok = ok and observed
        if not ok:
            raise SystemExit(f"FAIL, see {path}\n{clean[-800:].decode(errors='replace')}")
        scope = f" ({LINKED[case]})" if case in LINKED else ""
        print(f"PASS {path.name}{scope} in {time.monotonic()-start:.1f}s", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("--efi", type=Path, default=BUILD / "efi")
    parser.add_argument("--root-efi", type=Path, default=BUILD / "efi-root")
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--timeout", type=int, default=90)
    cases = ("el2", "el1", *REFUSALS)
    parser.add_argument("--case", choices=(*cases, "k27", *LINKED, *ROOT_REFUSALS, "all"), default="all",
                        help="full checks early VM. Use root-mount for the separate md0 test build.")
    parser.add_argument("--with-k27", action="store_true",
                        help="also build and execute the staged k27 cold assembly (Xcode)")
    parser.add_argument("--with-root", action="store_true",
                        help="include linked kernels, md0 readback and root fixture refusals in all")
    args = parser.parse_args()
    if args.with_k27:
        cases += ("k27",)
    if args.with_root:
        cases += (*LINKED, *ROOT_REFUSALS)
    for case in cases if args.case == "all" else (args.case,):
        run(args, case)
