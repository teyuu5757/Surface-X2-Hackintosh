#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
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
ROOT = HERE.parents[1]
BUILD = ROOT / "build/surface-m2"
sys.path.insert(0, str(ROOT / "kernel"))
from surface_adt import COUNTER, OUTPUT, build_surface_adt, check_surface_adt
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

KC_REFUSALS = {
    "pid1-invalid": b"unsupported inputs or exception level",
    "pid1-cache": b"boot refused: Compromised Data",
    "pid1-missing": b"boot refused: Compromised Data",
}

KC_CASES = {
    "amfi": "native AMFI, CoreTrust, Image4, CoreEntitlements and PID 1 before exec",
    "pid1-hcr": "post-EBS measured HCR replay, native EL2, signed dyld EL0 and SVC returns",
    "pid1": "signed dyld EL0 entry and system calls, no shared cache or desktop",
}

CHECKPOINT = {"checkpoint": "EL2 console stopped before root search", "fallback": "default M1 v1.3 menu entry"}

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
    refusals = {**REFUSALS, **ROOT_REFUSALS, **KC_REFUSALS}
    negative = case in refusals
    fileset = case in KC_CASES or case in KC_REFUSALS
    pid1 = fileset and case != "amfi"
    linked = case in LINKED or case in KC_CASES or case == "checkpoint"
    root = case == "root-mount" or case in ROOT_REFUSALS or fileset
    kc_test = None
    sample = None
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        media = work / "media"
        boot = media / "EFI/BOOT"
        menu = media / "EFI/UniXNU"
        if case in CHECKPOINT:
            from checkpoint import stage
            from k27_full import observe, virt_adt
            symbols = stage(media)
            provider = True
            if case == "checkpoint":
                # Keep the exact two-entry menu and change only the GIC geometry.
                tree = menu / "checkpoint.macho.adt"
                tree.write_bytes(virt_adt(tree.read_bytes()))
        else:
            boot.mkdir(parents=True)
            menu.mkdir()
            efi = args.root_efi if root and case != "root-disabled" else args.efi
            if pid1:
                efi = BUILD / ("efi-pid1-hcr" if case == "pid1-hcr" else "efi-pid1")
            shutil.copyfile(efi / "UniXNU.efi", boot / "BOOTAA64.EFI")
            shutil.copyfile(efi / "DarwinBoot.efi", menu / "DarwinBoot.efi")
        data = OUTPUT.read_bytes()
        check_surface_adt(data, parse_adt)
        if fileset:
            import kc
            from kc_guest import KCTest
            from k27_full import observe, virt_adt
            kernel, provider = kc.COLLECTION, True
            symbols, bounds, record = kc.verify()
            dyld = None
            if pid1:
                from pid1 import inputs
                image, cache, dyld = inputs()
                if case == "pid1-cache":
                    cache = cache[:-1] + bytes([cache[-1] ^ 1])
                if case != "pid1-missing":
                    (menu / "test.macho.trustcache").write_bytes(cache)
            data = virt_adt(build_surface_adt(), ramdisk=True, manifest=record, trust=pid1)
            kc_test = KCTest(work, bounds, dyld)
        elif case in LINKED:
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
            if negative and not fileset:
                data = virt_adt(build_surface_adt(), ramdisk=True)
            if pid1:
                sample, = struct.unpack_from("<Q", dyld, 4092)
                disk = bytearray(image)
                if case == "pid1-invalid":
                    disk[4096] ^= 1
            else:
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
        if case not in CHECKPOINT:
            (menu / "test.macho.adt").write_bytes(data)
            # Keep the same fileset for the refusal cases. Only the selected
            # disk or trust-cache input should differ from a successful boot.
            if linked or fileset:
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
        if linked or fileset:
            cpu += f",cntfrq={COUNTER}"
        cmd = [args.qemu, "-M", machine, "-cpu", cpu, "-smp", "1", "-accel", "tcg",
               "-m", "4096" if case == "small" else "8192", "-L", str(args.firmware.parent), "-bios", str(args.firmware),
               "-nodefaults", "-no-reboot", "-display", "none", "-serial", "stdio", "-monitor", "none",
               "-nic", "none", "-device", "ramfb", "-drive", f"if=none,id=test,format=raw,readonly=on,file=fat:ro:{media}",
               "-device", "virtio-blk-pci,drive=test"]
        wanted = [refusals[case], b"firmware retained"] if negative else [
            f"SURFACE-M2 before EBS EL{el}".encode(), b"M2-TEST after EBS: Mach-O entry",
            (b"M2-TEST EL2h VHE" if el == 2 else b"M2-TEST EL1") + b", MMU off, boot_args v2, ADT and 4 GiB OK",
            b"M2-TEST GOP marker OK", b"M2-TEST GICv3 " + (b"CNTHP IRQ 26 PASS" if el == 2 else b"CNTV IRQ 27 PASS")]
        if case == "fallback":
            wanted = [b"default 0 'm1'", b"boot: entry 'm1'", b"Surface Probe M1 v1.3"]
        if case == "novhe":
            wanted.insert(0, b"entry EL2 VH=0")
        if case == "k27":
            wanted = [b"SURFACE-M2 before EBS EL2",
                      b"M2-K27 EL2t MMU ON 4K TTBR1 high VA boot_args SP0 IRQ26 ERET PASS (arm_init stub)"]
        if linked:
            sock = work / "qmp.sock"
            cmd.extend(["-qmp", f"unix:{sock},server=on,wait=off"])
            if provider:
                # Preserve counters even if a later subsystem requests shutdown.
                cmd.append("-no-shutdown")
            wanted = [b"SURFACE-M2 before EBS EL2"]
            if case == "checkpoint":
                wanted.insert(0, b"boot: entry 'm2'")
            if root:
                wanted.insert(0, b"SURFACE-M2 root fixture md0 pa=")
                if pid1:
                    if case == "pid1-hcr":
                        wanted.append(b"M2-QEMU after EBS MMU off HCR=0x88000010 read back")
                    cmd.extend(["-d", "int", "-D", str(kc_test.trace)])
                else:
                    debug = work / "stop.sock"
                    cmd.extend(["-S", "-gdb", f"unix:{debug},server=on,wait=off"])
        observed = False
        start = time.monotonic()
        log = bytearray()
        select_m2 = case == "checkpoint"
        with sp.Popen(cmd, stdin=sp.PIPE if select_m2 else sp.DEVNULL, stdout=sp.PIPE, stderr=sp.STDOUT) as proc:
            client = None
            try:
                if case in ("root-mount", "amfi"):
                    from k27_full import stop_before_userspace
                    client = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                    target = "_load_init_program" if fileset else "_bsd_utaskbootstrap"
                    stop_before_userspace(client, debug, symbols[target], proc, start + args.timeout)
                while time.monotonic() - start < args.timeout:
                    if not select.select([proc.stdout], [], [], 1)[0]:
                        continue
                    chunk = os.read(proc.stdout.fileno(), 65536)
                    if not chunk:
                        break
                    log.extend(chunk)
                    if select_m2 and b"menu: shown 2 entries" in log:
                        proc.stdin.write(b"2")
                        proc.stdin.flush()
                        select_m2 = False
                    if wanted[-1] in log or b"M2-TEST FAIL" in log or b"returned Unsupported" in log:
                        break
                if linked and wanted[-1] in log:
                    try:
                        observed = observe(sock, log, symbols, start + args.timeout, case, sample, kc_test)
                    except (RuntimeError, ValueError, TimeoutError) as exc:
                        log.extend(f"\nFAIL: {exc}\n".encode())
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
        if negative or case == "fallback":
            ok = ok and b"before EBS" not in clean and b"M2-TEST" not in clean
        if linked:
            ok = ok and observed
        if not ok:
            raise SystemExit(f"FAIL, see {path}\n{clean[-800:].decode(errors='replace')}")
        description = LINKED.get(case) or CHECKPOINT.get(case) or KC_CASES.get(case)
        scope = f" ({description})" if description else ""
        print(f"PASS {path.name}{scope} in {time.monotonic()-start:.1f}s", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("--efi", type=Path, default=BUILD / "efi")
    parser.add_argument("--root-efi", type=Path, default=BUILD / "efi-root")
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--timeout", type=int, default=90)
    cases = ("el2", "el1", *REFUSALS)
    parser.add_argument("--case", choices=(*cases, "k27", *LINKED, *ROOT_REFUSALS, *KC_CASES, *KC_REFUSALS, *CHECKPOINT, "all"), default="all",
                        help="full checks early VM. Use root-mount for the separate md0 test build.")
    parser.add_argument("--with-k27", action="store_true",
                        help="also build and execute the staged k27 cold assembly (Xcode)")
    parser.add_argument("--with-root", action="store_true",
                        help="include linked kernels, md0 readback and root fixture refusals in all")
    parser.add_argument("--with-kc", action="store_true",
                        help="also verify native AMFI and the pinned macOS PID 1 pair")
    parser.add_argument("--with-checkpoint", action="store_true",
                        help="include the two-entry M1 and kernel console diagnostic")
    args = parser.parse_args()
    if args.with_k27:
        cases += ("k27",)
    if args.with_root:
        cases += (*LINKED, *ROOT_REFUSALS)
    if args.with_kc:
        cases += (*KC_CASES, *KC_REFUSALS)
    if args.with_checkpoint:
        cases += tuple(CHECKPOINT)
    for case in cases if args.case == "all" else (args.case,):
        run(args, case)
