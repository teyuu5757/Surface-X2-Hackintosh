#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.6. The three partitions on the internal disk that are ours, and tables of partitions (GPT) as such.

Everything that has to know them reads this file, or is compared with it by tests/storage/test_install.py: the driver
(drivers/storage/NvmeDisk.h), the loader (boot/OwnStart.h) and the program that installs (installer/internal/install.c)."""
import struct
from uuid import UUID, uuid4
import zlib

MIB = 1 << 20
SECTOR = 512
ISC = UUID("69646961-6700-11AA-AA11-00306543ECAC")
APFS = UUID("7C3457EF-0000-11AA-AA11-00306543ECAC")
# Made for this project (uuidgen): no other system has a use for a partition of these types, so none touches them.
BOOT = UUID("41898BF9-D498-4671-A279-81D49CC53388")         # on the internal disk: FAT32, the menu, the loader and the kernel
PAYLOAD = UUID("AC7CA2EF-2AD4-464D-B9FA-D5054C8DE961")      # on the external disk: what is copied to the internal one, byte by byte
# Name, type and size in MiB, in the order in which Windows' diskpart makes them.
OWN = (("boot", BOOT, 1024), ("isc", ISC, 500), ("system", APFS, 150 * 1024))


def payload_name(name):
    return "Surface X2 " + name


def entry(kind, first, last, name="", unique=None, flags=0):
    return (kind.bytes_le + (unique or uuid4()).bytes_le + struct.pack("<QQQ", first, last, flags) +
            name.encode("utf-16-le").ljust(72, b"\0"))


def tables(entries, sectors, disk=None):
    """The primary table with the protective MBR (34 sectors) and the one at the end (33 sectors)."""
    rows = b"".join(entries).ljust(128 * 128, b"\0")
    if len(rows) != 128 * 128:
        raise ValueError("too many partitions")
    disk = disk or uuid4()

    def header(here, other, at):
        plain = struct.pack("<8sIIIIQQQQ16sQIII", b"EFI PART", 0x10000, 92, 0, 0, here, other, 34, sectors - 34,
                            disk.bytes_le, at, 128, 128, zlib.crc32(rows))
        return (plain[:16] + struct.pack("<I", zlib.crc32(plain)) + plain[20:]).ljust(SECTOR, b"\0")

    mbr = bytes(446) + struct.pack("<B3sB3sII", 0, b"\0\2\0", 0xee, b"\xff\xff\xff", 1, min(sectors - 1, 0xffffffff)) + bytes(48) + b"\x55\xaa"
    return (mbr + header(1, sectors - 1, 2) + rows, rows + header(sectors - 1, 1, sectors - 33))


def read(stream, sectors=None):
    """The partitions of a disk, a file or a device: (number, type, unique, first, last, name). Checks both sums of the primary table."""
    stream.seek(0)
    start = stream.read(34 * SECTOR)
    head = bytearray(start[SECTOR:SECTOR + 92])
    magic, _, size, crc, _, here, other, low, high, disk, at, count, each, listed = struct.unpack("<8sIIIIQQQQ16sQIII", head)
    head[16:20] = bytes(4)
    if (magic != b"EFI PART" or size != 92 or here != 1 or at != 2 or count != 128 or each != 128 or zlib.crc32(head) != crc or
            zlib.crc32(start[1024:]) != listed or (sectors and other != sectors - 1)):
        raise ValueError("no table of partitions as expected")
    found = []
    for i in range(count):
        row = start[1024 + 128 * i:1152 + 128 * i]
        if any(row[:16]):
            first, last = struct.unpack("<QQ", row[32:48])
            found.append((i + 1, UUID(bytes_le=row[:16]), UUID(bytes_le=row[16:32]), first, last, row[56:].decode("utf-16-le").split("\0")[0]))
    return found
