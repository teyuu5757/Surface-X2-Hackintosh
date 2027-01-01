#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Build the standalone AArch64 EFI probe and package only its public files."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import shutil
from struct import unpack_from
import subprocess
import tempfile
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BUILD = ROOT / "build/surface-probe"
EFI = "EFI/BOOT/BOOTAA64.EFI"
PACKAGE = "SurfaceProbe-M0-M1-arm64.zip"


def linker():
    path = os.getenv("LLD_LINK") or shutil.which("lld-link")
    if path:
        return path
    if shutil.which("rustc"):
        sysroot = subprocess.check_output(["rustc", "--print", "sysroot"], text=True).strip()
        for candidate in (Path(sysroot) / "lib/rustlib").glob("*/bin/gcc-ld/lld-link"):
            if os.access(candidate, os.X_OK):
                return str(candidate)
    raise SystemExit("Set LLD_LINK to lld-link or install LLVM lld")


def check_pe(data):
    """Reject wrong targets, unresolved host dependencies and stripped relocations."""
    (pe,) = unpack_from("<I", data, 0x3C)
    sig, machine, count, _, _, _, size, flags = unpack_from("<4sHHIIIHH", data, pe)
    opt = pe + 24
    if (data[:2] != b"MZ" or sig != b"PE\0\0" or machine != 0xAA64 or flags & 1
            or size < 240 or unpack_from("<H", data, opt)[0] != 0x20B
            or unpack_from("<H", data, opt + 68)[0] != 10
            or unpack_from("<I", data, opt + 108)[0] != 16):
        raise ValueError("Expected relocatable ARM64 PE32+ EFI application")
    dirs = [unpack_from("<II", data, opt + 112 + 8 * i) for i in range(16)]
    if any(dirs[i] != (0, 0) for i in (1, 4, 12, 13)):
        raise ValueError("Unexpected imports or signature")
    entry = unpack_from("<I", data, opt + 16)[0]
    reloc, length = dirs[5]
    code_ok = reloc_ok = False
    for i in range(count):
        section = opt + size + 40 * i
        virtual, start, raw, offset = unpack_from("<IIII", data, section + 8)
        attr = unpack_from("<I", data, section + 36)[0]
        if offset + raw > len(data):
            raise ValueError("Truncated section")
        end = start + min(virtual, raw)
        if attr & 0x20000000 and start <= entry < end:
            code_ok = True
        if length >= 8 and start <= reloc and reloc + length <= end:
            reloc_ok = True
    if not code_ok or not reloc_ok:
        raise ValueError("Missing executable entry point or relocation directory")


def compile_efi(tmp, vhe=False):
    cc = os.getenv("CLANG", "clang")
    objects = []
    for name in ("main", "facts"):
        obj = tmp / (name + ".obj")
        subprocess.run([cc, "--target=aarch64-pc-windows-msvc", "-std=c11", "-ffreestanding",
                        "-fno-stack-protector", "-mno-stack-arg-probe", "-mgeneral-regs-only",
                        "-mstrict-align", "-O2", "-Wall", "-Wextra", "-Werror", "-c",
                        *(["-DSURFACE_VHE_PROBE"] if vhe else []),
                        HERE / "efi" / (name + ".c"), "-o", obj], check=True)
        objects.append(obj)
    dest = tmp / "BOOTAA64.EFI"
    subprocess.run([linker(), "/machine:arm64", "/subsystem:efi_application", "/entry:efi_main",
                    "/nodefaultlib", "/timestamp:0", "/opt:ref", "/base:0",
                    "/out:" + str(dest), *objects], check=True)
    data = dest.read_bytes()
    check_pe(data)
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--vhe", action="store_true", help="separate read-only M1 v1.3 CPU feature probe")
    args = parser.parse_args()
    build = BUILD / "v1.3" if args.vhe else BUILD
    package = build / PACKAGE
    build.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        files = {
            EFI: compile_efi(Path(tmp), args.vhe),
            "Collect-Surface.ps1": (HERE / "Collect-Surface.ps1").read_bytes(),
            "LICENSE.txt": (ROOT / "LICENSE").read_bytes(),
        }
    for lang in ("zh-CN", "en"):
        files[f"README.{lang}.md"] = (ROOT / "docs" / lang / "surface-probe.md").read_bytes()
    files["SHA256SUMS.txt"] = "".join(f"{sha256(data).hexdigest()}  {name}\n"
                                       for name, data in files.items()).encode("ascii")
    with ZipFile(package, "w") as archive:
        for name, data in files.items():
            dest = build / "usb" / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
            archive.writestr(ZipInfo(name), data, compress_type=ZIP_DEFLATED)
    with ZipFile(package) as archive:
        if archive.namelist() != list(files) or any(archive.read(k) != v for k, v in files.items()):
            raise ValueError("Archive verification failed")
    print(f"{EFI}  ARM64 EFI application, unsigned, {len(files[EFI])} bytes")
    print(f"{sha256(package.read_bytes()).hexdigest()}  {package.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
