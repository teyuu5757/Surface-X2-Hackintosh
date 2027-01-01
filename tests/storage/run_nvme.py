#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Reads and writes an emulated NVMe disk through an emulated SMMUv3 with the code of drivers/storage (nvme_qemu.cpp).

  run_nvme.py QEMU       QEMU: the emulator (scripts/release/loader.sh has its place)

The container of kernel/prepare-linux.py has the linker. The disk is a sparse file of the size of the Surface's, with a table of partitions
as Windows makes it and with our three partitions; afterwards everything but these must be as it was."""
import hashlib
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import uuid
import zlib

HERE = Path(__file__).resolve().parent
SECTORS = 1000215216
PARTS = [("C12A7328-F81F-11D2-BA4B-00A0C93EC93B", 2048, 534527), ("E3C9E316-0B5C-4DB8-817D-F92DF00215AE", 534528, 567295),
         ("EBD0A0A2-B9E5-4433-87C0-68B6B72699C7", 567296, 659999743), ("41898BF9-D498-4671-A279-81D49CC53388", 659999744, 662096895),
         ("69646961-6700-11AA-AA11-00306543ECAC", 662096896, 663120895), ("7C3457EF-0000-11AA-AA11-00306543ECAC", 663120896, 977693695),
         ("DE94BBA4-06D1-4D40-A16A-BFD50179D6AC", 997001216, 1000213503)]
KINDS = (1, 2, 3, 9, 7, 6, 4)          # as NvmeDisk.h counts the types
OWN = (3, 4, 5)
FLAGS = ["--target=aarch64-none-elf", "-std=c++17", "-O2", "-ffreestanding", "-fno-exceptions", "-fno-rtti", "-fno-builtin", "-fno-stack-protector",
         "-fno-threadsafe-statics", "-mgeneral-regs-only", "-mstrict-align", "-mno-outline-atomics", "-fno-pic", "-Wall", "-Wextra", "-Werror"]


FILLED = [(599990, 2100), (SECTORS - 310, 310)]


def sector(n):
    return hashlib.sha512(b"%d" % n).digest() * 8


def table():
    entries = b"".join(uuid.UUID(t).bytes_le + uuid.uuid4().bytes + struct.pack("<QQQ", a, b, 0) + bytes(72) for t, a, b in PARTS).ljust(16384, b"\0")
    head = lambda crc: struct.pack("<8sIIIIQQQQ16sQIII", b"EFI PART", 0x10000, 92, crc, 0, 1, SECTORS - 1, 34, SECTORS - 34, uuid.uuid4().bytes, 2, 128, 128, zlib.crc32(entries))
    plain = head(0)
    return plain[:16] + struct.pack("<I", zlib.crc32(plain)) + plain[20:] + bytes(512 - 92) + entries


def others():
    """The stretches of the disk that are not ours."""
    ours = [PARTS[i][1:] for i in OWN]
    at = 0
    for a, b in ours:
        if a > at:
            yield at, a
        at = b + 1
    yield at, SECTORS


def outside(disk, first, end):
    """What is there, but for the holes of the file."""
    digest, at = hashlib.sha256(), first * 512
    with disk.open("rb", buffering=0) as f:
        while at < end * 512:
            try:
                at = os.lseek(f.fileno(), at, os.SEEK_DATA)
            except OSError:
                break
            if at >= end * 512:
                break
            f.seek(at)
            data = f.read(min(1 << 20, end * 512 - at))
            if any(data):
                digest.update(b"%d " % at + data)
            at += len(data)
    return digest.hexdigest()


def main(qemu):
    own = HERE.parents[1] / "build/container"              # of this worktree alone (scripts/release/env.sh)
    name = f"name=^{own.read_text().strip()}$" if own.exists() else "name=surface-k27"
    container, = subprocess.run(["docker", "ps", "--filter", name, "--format", "{{.Names}}"], check=True, capture_output=True, text=True).stdout.split()
    with tempfile.TemporaryDirectory() as work:
        work = Path(work)
        subprocess.run(["xcrun", "clang++", *FLAGS, "-c", str(HERE / "nvme_qemu.cpp"), "-o", str(work / "t.o")], check=True)
        linked = subprocess.run(["docker", "exec", "-i", container, "bash", "-c", "d=$(mktemp -d); cat > $d/t.o; "
                                 "/usr/lib/llvm-21/bin/ld.lld -Ttext=0x40200000 -z max-page-size=4096 --section-start=.first=0x40100000 -e _start $d/t.o -o $d/t >&2 && cat $d/t; rm -r $d"],
                                input=(work / "t.o").read_bytes(), check=True, capture_output=True)
        (work / "t").write_bytes(linked.stdout)
        disk = work / "disk"
        with disk.open("wb") as f:
            f.truncate(SECTORS * 512)
            f.seek(512)
            f.write(table())
            # Something else in every sector: around 600000 and at the end.
            for first, count in FILLED:
                f.seek(first * 512)
                f.write(b"".join(sector(first + i) for i in range(count)))
        before = [outside(disk, a, b) for a, b in others()]
        out = subprocess.run([qemu, "-M", "virt,iommu=smmuv3,highmem=off,gic-version=3", "-global", "arm-smmuv3.stage=2", "-cpu", "max", "-m", "1G", "-accel", "tcg",
                              "-display", "none", "-monitor", "none", "-nic", "none", "-serial", "stdio", "-no-reboot", "-kernel", str(work / "t"),
                              "-device", "pcie-root-port,id=rp,bus=pcie.0,addr=1.0,chassis=1", "-drive", f"if=none,id=d,format=raw,file={disk}",
                              "-device", "nvme,bus=rp,drive=d,serial=none"], capture_output=True, text=True, timeout=40, stdin=subprocess.DEVNULL)
        text = out.stdout + out.stderr
        print(text, end="")
        assert [outside(disk, a, b) for a, b in others()] == before, "something that is not ours was written"
        with disk.open("rb") as f:
            for k, i in enumerate(OWN):
                _, first, last = PARTS[i]
                for n in (9, 256, 1):           # in this order, each over the ones before
                    for lba in (first, last + 1 - n):
                        f.seek(lba * 512)
                        want = bytes((j * 7 + (j >> 9) + lba + k) & 255 for j in range(n * 512))
                        got = f.read(n * 512)
                        # The last one is whole; of the larger ones what the later ones have left.
                        keep = {1: got == want, 256: got[512:-512] == want[512:-512], 9: True}[n]
                        assert keep, (i, lba, n)
    rounds = [dict((k, int(v)) for k, v in re.findall(r"(\w+)=(\d+)", line)) for line in text.splitlines() if line.startswith("round")]
    assert len(rounds) == 3 and "end" in text.splitlines(), "it did not come to the end"
    *goods, astray = rounds
    want = dict(why=0, place=11, table=0, cause=0, syncs=3, events=0, answers=9, stopped=0, holds=0, sectors=SECTORS, crc=3, used=7, gerror=0)
    for good in goods:
        assert {k: good[k] for k in want} == want, good
    reads = [tuple(map(int, m)) for m in re.findall(r"read first=(\d+) count=(\d+) piece=\d+ rc=(\d+) crc=(\d+)", text)]
    assert len(reads) == 14
    for first, count, rc, crc in reads:
        assert not rc and crc == zlib.crc32(b"".join(sector(first + i) for i in range(count))), (first, count, rc)
    # Afterwards the disk is shut down as it should be; a sector beyond the end was never asked for (10: an address that cannot be).
    assert re.findall(r"closed (.*)", text)[:2] == ["stopped=1 holds=0 beyond=10 events=0"] * 2
    parts = re.findall(r"part type=(\d+) first=(\d+) sectors=(\d+)", text)
    assert [tuple(map(int, p)) for p in parts] == 2 * [(k, a, b - a + 1) for k, (_, a, b) in zip(KINDS, PARTS)]
    assert "own why=0 parts=3 bad=0 refused=14 different=0 events=0" in text
    # The first MiB of these four is filled, the rest is empty.
    filled = {f + i for f, n in FILLED for i in range(n)}
    want = 0
    for piece in range(32):
        data = b"".join(sector(s) if s in filled else bytes(512) for s in range(599990 + piece * 256, 599990 + piece * 256 + 256))
        want ^= zlib.crc32(data) * (2 * piece + 1) & 0xffffffff
    lanes = [tuple(map(int, m)) for m in re.findall(r"lanes bad=(\d+) deep=(\d+) turned=\d+ sums=(\d+) events=(\d+)", text)]
    assert lanes == 2 * [(0, 42, want, 0)], (lanes, want)
    # Sent beside its buffer, the disk gets nothing and says so (stuck or silent), and the SMMU has a line about it: no translation (0x10).
    assert astray["why"] in (16, 18) and astray["events"] >= 1 and astray["kind"] == 0x10 and not astray["answers"] and not astray["gerror"], astray
    print("PASS an NVMe disk: every sector as written, through a table of its own, whichever comes first, kept inside it, and only our own partitions written")


if __name__ == "__main__":
    main(sys.argv[1])
