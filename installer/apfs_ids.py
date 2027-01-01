#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.6. New identities for an APFS container that nobody has mounted: its own, those of its volumes and that of its volume group.

A system that is copied block by block has the identities of the original, and macOS would take one disk for the other. Apple's own tool for
that, apfs.util -s, gave new ones to the container and all volumes of an iSC container, but stopped after four of the six volumes of a
system's container, without an error (measured with macOS 27.2 on 2026-12-30). It showed what has to be changed: the superblock of the
container, the current one of each volume, and the bag of keys, which is encrypted with the container's identity. Here the superblocks that
belong to snapshots are changed as well, for they have the same identities, and so is the bag of the Data volume (who may unlock it, also
when nothing is locked), which is encrypted with that volume's identity.

By Apple's "Apple File System Reference" (2020-06-22). Every block that is changed has to have a right checksum before; a volume with
encrypted files, more than one device or a feature that is not known here is refused. fsck_apfs has the last word (internal_image.py)."""
import ctypes
import struct
from uuid import UUID, uuid4

BLOCK = 4096
UNENCRYPTED = 1


def fletcher(block):
    low = high = 0
    for word in struct.unpack("<1024I", block)[2:]:
        low = (low + word) % 0xffffffff
        high = (high + low) % 0xffffffff
    first = 0xffffffff - (low + high) % 0xffffffff
    return (0xffffffff - (low + first) % 0xffffffff) << 32 | first


def q(block, at):
    return struct.unpack_from("<Q", block, at)[0]


def d(block, at):
    return struct.unpack_from("<I", block, at)[0]


def xts(key, data, block_number, encrypt):
    """AES-XTS as APFS has it: units of 512 bytes, numbered from the start of the container; both halves of the key are the identity."""
    system = ctypes.CDLL("/usr/lib/libSystem.B.dylib")
    ref = ctypes.c_void_p()
    # Mode 8 is XTS; algorithm 0 AES; no padding; the tweak's key is the second half.
    if system.CCCryptorCreateWithMode(0 if encrypt else 1, 8, 0, 0, None, key, ctypes.c_size_t(16), key, ctypes.c_size_t(16), 0, 0, ctypes.byref(ref)):
        raise OSError("no AES-XTS")
    out = b""
    try:
        for i in range(0, len(data), 512):
            piece, moved = ctypes.create_string_buffer(512), ctypes.c_size_t()
            tweak = struct.pack("<QQ", block_number * (BLOCK // 512) + i // 512, 0)
            call = system.CCCryptorEncryptDataBlock if encrypt else system.CCCryptorDecryptDataBlock
            if call(ref, tweak, data[i:i + 512], ctypes.c_size_t(512), piece):
                raise OSError("AES-XTS failed")
            out += piece.raw
    finally:
        system.CCCryptorRelease(ref)
    return out


class Container:
    def __init__(self, stream, at):
        self.stream, self.at = stream, at
        zero = self.read(0)
        if zero[32:36] != b"NXSB" or d(zero, 36) != BLOCK or fletcher(zero) != q(zero, 0) or d(zero, 104) >> 31:
            raise ValueError("no container as expected")
        base, count = q(zero, 112), d(zero, 104)
        self.heads = {0: zero}
        for i in range(base, base + count):
            block = self.read(i)
            if block[32:36] == b"NXSB" and fletcher(block) == q(block, 0):
                self.heads[i] = block
        self.head = max(self.heads.values(), key=lambda b: q(b, 16))
        if len({b[72:88] for b in self.heads.values()}) != 1:
            raise ValueError("its superblocks have different identities")
        self.uuid = UUID(bytes=self.head[72:88])
        if any(self.head[1280:1296]) or q(self.head, 1264) or q(self.head, 64) != 2:
            raise ValueError("a container of another kind")
        where = {}
        for key, value in self.tree(q(self.checked(q(self.head, 160)), 48), 16, 16):
            oid, xid = struct.unpack("<QQ", key)
            where.setdefault(oid, []).append((xid, *struct.unpack("<IIQ", value)))
        self.volumes = []           # (place, superblock, places of its snapshots' superblocks)
        for i in range(100):
            oid = q(self.head, 184 + 8 * i)
            if oid:
                _, flags, _, place = max(where[oid])
                block = self.checked(place)
                if block[32:36] != b"APSB" or flags or q(block, 264) & UNENCRYPTED != UNENCRYPTED:
                    raise ValueError("a volume of another kind, or an encrypted one")
                old = [place for place in self.snapshots(block)]
                if len(old) != q(block, 216):
                    raise ValueError("not all snapshots found")
                self.volumes.append((place, block, old))

    def read(self, number):
        self.stream.seek(self.at + number * BLOCK)
        block = self.stream.read(BLOCK)
        if len(block) != BLOCK:
            raise OSError("the container ends too early")
        return block

    def checked(self, number):
        block = self.read(number)
        if fletcher(block) != q(block, 0):
            raise ValueError(f"block {number} is damaged")
        return block

    def tree(self, number, key_size=0, value_size=0):
        """Keys and values of a tree whose nodes are named by their place."""
        block = self.checked(number)
        flags, _, count = struct.unpack_from("<HHI", block, 32)
        off, length = struct.unpack_from("<HH", block, 40)
        table, keys, end = 56 + off, 56 + off + length, BLOCK - (40 if flags & 1 else 0)
        for i in range(count):
            if flags & 4:
                k, v = struct.unpack_from("<HH", block, table + 4 * i)
                kn, vn = key_size, value_size if flags & 2 else 8
            else:
                k, kn, v, vn = struct.unpack_from("<HHHH", block, table + 8 * i)
            key, value = block[keys + k:keys + k + kn], block[end - v:end - v + vn]
            if flags & 2:
                yield key, value
            else:
                yield from self.tree(q(value, 0), key_size, value_size)

    def snapshots(self, volume):
        if q(volume, 216):
            for key, value in self.tree(q(volume, 152)):
                if q(key, 0) >> 60 == 1:            # the record of a snapshot: the second word is where its superblock is
                    yield q(value, 8)

    def bag(self, identity, number, kind):
        """A bag of keys, as it is when it is opened with IDENTITY. KIND: b"keys" for the container's, b"recs" for a volume's."""
        plain = xts(identity.bytes, self.read(number), number, False)
        if fletcher(plain) != q(plain, 0) or plain[24:28] != kind[::-1]:
            raise ValueError(f"the bag of keys in block {number} does not open")
        return plain

    @staticmethod
    def large():
        raise ValueError("a larger bag of keys")

    @staticmethod
    def entries(bag):
        """(whose, tag, content)"""
        version, count, size = struct.unpack_from("<HHI", bag, 32)
        at = 48
        if version != 2 or size > BLOCK - 32:
            raise ValueError("a bag of another kind")
        for _ in range(count):
            tag, length = struct.unpack_from("<HH", bag, at + 16)
            yield UUID(bytes=bytes(bag[at:at + 16])), tag, bag[at + 24:at + 24 + length]
            at += (24 + length + 15) & ~15

    def bags(self):
        """(place, whose, kind): the container's, then those of the volumes that it names."""
        place, count = q(self.head, 1296), q(self.head, 1304)
        if count:
            yield place, count, self.uuid, b"keys"
            for whose, tag, content in self.entries(self.bag(self.uuid, place, b"keys")):
                if tag != 3 or len(content) != 16:          # a place of unlock records; anything else is a key
                    raise ValueError("there are keys in the bag")
                yield (*struct.unpack("<QQ", content), whose, b"recs")

    def write(self, number, block):
        block = bytearray(block)
        block[:8] = struct.pack("<Q", fletcher(block))
        self.stream.seek(self.at + number * BLOCK)
        self.stream.write(block)
        return bytes(block)

    def rename(self):
        """Returns old identity -> new one, for the container, the volumes and the group."""
        new = {self.uuid: uuid4()}
        for _, block, _ in self.volumes:
            for at in (240, 1008):
                known = UUID(bytes=block[at:at + 16])
                if known.int:
                    new.setdefault(known, uuid4())
        change = lambda block, at: new[UUID(bytes=block[at:at + 16])].bytes if any(block[at:at + 16]) else bytes(16)
        bags = [(place, whose, kind, self.bag(whose, place, kind)) for place, count, whose, kind in self.bags() if count == 1 or self.large()]
        for number, block in self.heads.items():
            self.write(number, block[:72] + new[self.uuid].bytes + block[88:])
        for number, block, old in self.volumes:
            for n in (number, *old):
                b = self.checked(n)
                if b[32:36] != b"APSB":
                    raise ValueError("no superblock of a snapshot")
                self.write(n, b[:240] + change(b, 240) + b[256:1008] + change(b, 1008) + b[1024:])
        for place, whose, kind, bag in bags:
            # Its entries name the volumes they are for.
            for before, after in new.items():
                bag = bag.replace(before.bytes, after.bytes)
            bag = struct.pack("<Q", fletcher(bag)) + bag[8:]
            self.stream.seek(self.at + place * BLOCK)
            self.stream.write(xts(new[whose].bytes, bag, place, True))
            self.stream.flush()
            self.bag(new[whose], place, kind)
        self.stream.flush()
        return new
