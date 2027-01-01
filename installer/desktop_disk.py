#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Append the boot ESP to a separate regular-file copy of the prepared disk."""
import argparse
import hashlib
import os
from pathlib import Path
import stat
import struct
import subprocess as sp
import tempfile
from uuid import UUID

import system_image as system

ESP_SECTORS = 512 * 1024 * 1024 // 512
ESP_TYPE = UUID("C12A7328-F81F-11D2-BA4B-00A0C93EC93B")


def fingerprint(image):
    meta = image.lstat()
    if not stat.S_ISREG(meta.st_mode):
        raise ValueError("expected a regular disk image")
    return meta.st_dev, meta.st_ino, meta.st_size, meta.st_mtime_ns


def entries(image):
    # system.inspect has already checked both GPT headers, entry sizes and CRCs.
    with image.open("rb") as stream:
        stream.seek(512 + 72)
        lba, count = struct.unpack("<QI", stream.read(12))
        stream.seek(lba * 512)
        return [stream.read(128) for _ in range(count)]


def verified_esp(folder):
    names = {"EFI/BOOT/BOOTAA64.EFI", "License-corecrypto.txt"}
    names.update("EFI/UniXNU/" + name for name in
                 ("DarwinBoot.efi", "unixnu.toml", "m5.kc", "m5.kc.adt", "m5.kc.trustcache"))
    files = list(folder.rglob("*"))
    if (folder.is_symlink() or any(p.is_symlink() for p in files) or
            {p.relative_to(folder).as_posix() for p in files if p.is_file()} != names | {"SHA256SUMS"}):
        raise ValueError("invalid desktop ESP")
    checksums = "".join(f"{hashlib.sha256((folder / name).read_bytes()).hexdigest()}  {name}\n"
                        for name in sorted(names))
    if (folder / "SHA256SUMS").read_text() != checksums:
        raise ValueError("invalid desktop ESP")
    return names


def append_esp(source, disk, esp):
    before, copy = fingerprint(source), fingerprint(disk)
    if before[:2] == copy[:2] or before[2] != copy[2] or disk.stat().st_nlink != 1:
        raise ValueError("use a fresh separate copy of the prepared image")
    layout = system.inspect(source, partition_ids=True)
    if layout["sector"] != 512 or system.inspect(disk, partition_ids=True) != layout:
        raise ValueError("copy does not match the prepared 512-byte GPT")
    original = entries(source)
    if ([i for i, row in enumerate(original) if any(row[:16])] != [0, 1, 2] or
            entries(disk) != original):
        raise ValueError("expected the original three installer partitions")
    names = verified_esp(esp)
    first = (before[2] // 512 + 2047) // 2048 * 2048
    last = first + ESP_SECTORS - 1
    with disk.open("r+b") as stream:
        stream.truncate((last + 1 + 2048) * 512)
    sp.run(["sgdisk", "-e", f"-n4:{first}:{last}", "-t4:EF00", "-c4:SURFACE-M5", disk], check=True)
    sp.run(["sgdisk", "-v", disk], check=True)
    new = entries(disk)
    if (system.inspect(disk, partition_ids=True) != layout or
            new[:3] != original[:3] or new[4:] != original[4:] or
            UUID(bytes_le=new[3][:16]) != ESP_TYPE or
            struct.unpack_from("<QQ", new[3], 32) != (first, last)):
        raise ValueError("the original APFS partitions changed")
    fat = f"{disk}@@{first * 512}"
    sp.run(["mformat", "-i", fat, "-F", "-T", str(ESP_SECTORS), "-v", "SURFACEM5", "::"], check=True)
    sp.run(["mcopy", "-i", fat, "-s", esp / "EFI", esp / "License-corecrypto.txt",
            esp / "SHA256SUMS", "::"], check=True)
    with tempfile.TemporaryDirectory() as tmp:
        sp.run(["mcopy", "-i", fat, "-s", "::/*", tmp], check=True)
        if verified_esp(Path(tmp)) != names or (Path(tmp) / "SHA256SUMS").read_bytes() != (esp / "SHA256SUMS").read_bytes():
            raise ValueError("ESP readback does not match the staged package")
    if fingerprint(source) != before or system.inspect(disk, partition_ids=True) != layout:
        raise ValueError("disk geometry or source changed during assembly")
    print("Verified APFS GPT identities and every EFI file in the new image")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="read-only original prepared mac.img")
    parser.add_argument("disk", type=Path, help="fresh separate regular-file copy to extend")
    parser.add_argument("esp", type=Path, help="staged 26C60 desktop ESP")
    options = parser.parse_args()
    os.umask(0o077)
    append_esp(options.source, options.disk, options.esp)
