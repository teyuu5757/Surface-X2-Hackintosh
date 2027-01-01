# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Sparse test-only USB GPT disk. No host devices, identities or system files."""
import hashlib
import shutil
import struct
import uuid
import zipfile
import zlib


def captured_layout(primary, secondary):
    """Admit only the two-partition T5 GPT captured before installation."""
    if (len(primary) != 34*512 or len(secondary) != 33*512 or primary[450] != 0xee or
            primary[510:512] != b"\x55\xaa" or primary[1024:] != secondary[:-512]):
        raise ValueError("bad GPT copies")
    last, = struct.unpack_from("<Q", primary, 512+32)
    entries = primary[1024:]
    if (not 32768+1048576+33 <= last < 1 << 32 or any(entries[256:]) or
            struct.unpack_from("<QQ", entries, 32) != (34,32767) or
            struct.unpack_from("<QQ", entries, 160) != (32768,32768+1048576-1)):
        raise ValueError("unexpected backup geometry")
    head, tail = primary[512:1024], secondary[-512:]
    if head[40:72] != tail[40:72]:
        raise ValueError("inconsistent GPT metadata")
    for h,here,other,table in ((head,1,last,2),(tail,last,1,last-32)):
        crc, = struct.unpack_from("<I", h, 16)
        if (h[:8] != b"EFI PART" or struct.unpack_from("<II",h,8) != (65536,92) or
                struct.unpack_from("<QQQQ",h,24) != (here,other,34,last-33) or
                struct.unpack_from("<QIII",h,72) != (table,128,128,zlib.crc32(entries)) or
                zlib.crc32(h[:16]+bytes(4)+h[20:92]) != crc):
            raise ValueError("damaged GPT header")
    return (last+1)*512


def restore_capture(path, archive):
    """Reconstruct a sparse disk inside the test directory. No extraction to named paths."""
    checksum = archive.with_suffix(".hash")
    if (archive.suffix != ".zip" or archive.is_symlink() or not archive.is_file() or
            archive.stat().st_size > 540*1024**2 or checksum.is_symlink() or
            not checksum.is_file() or checksum.stat().st_size > 68):
        raise ValueError("expected a local capture with a SHA-256 sidecar")
    with archive.open("rb") as f:
        digest = hashlib.sha256()
        for chunk in iter(lambda: f.read(1024**2), b""):
            digest.update(chunk)
        if digest.hexdigest() != checksum.read_text(encoding="ascii").strip().lower():
            raise ValueError("capture digest mismatch")
        f.seek(0)
        with zipfile.ZipFile(f) as z:
            if sorted((i.filename,i.file_size) for i in z.infolist()) != [
                    ("esp.bin",512*1024**2), ("primary.bin",34*512), ("secondary.bin",33*512)]:
                raise ValueError("unexpected capture contents")
            head, tail = z.read("primary.bin"), z.read("secondary.bin")
            size = captured_layout(head, tail)
            with path.open("xb") as disk:
                disk.write(head)
                disk.seek(32768*512)
                with z.open("esp.bin") as esp:
                    shutil.copyfileobj(esp, disk, 1024**2)
                if disk.tell() != (32768+1048576)*512:
                    raise ValueError("short FAT32 backup")
                disk.seek(size-len(tail))
                disk.write(tail)


def make_disk(path, marker):
    start, length, total = 32768, 1048576, 32768+1048576+2048
    disk = uuid.uuid4().bytes_le
    table = bytearray(16384)
    for i,(kind,lo,end) in enumerate([
        ("e3c9e316-0b5c-4db8-817d-f92df00215ae",34,start-1),
        ("c12a7328-f81f-11d2-ba4b-00a0c93ec93b",start,start+length-1)]):
        struct.pack_into("<16s16sQQ",table,i*128,uuid.UUID(kind).bytes_le,uuid.uuid4().bytes_le,lo,end)
    with path.open("xb") as f:
        f.truncate(total*512)

        def put(lba, data):
            f.seek(lba*512)
            f.write(data)
        mbr = bytearray(512)
        mbr[450] = 0xee
        struct.pack_into("<II",mbr,454,1,total-1)
        mbr[510:] = b"\x55\xaa"
        put(0,mbr)
        for here,other,entries in [(1,total-1,2),(total-1,1,total-33)]:
            hdr = bytearray(struct.pack("<8sIIII4Q16sQIII",b"EFI PART",65536,92,0,0,here,other,
                        34,total-34,disk,entries,128,128,zlib.crc32(table)))
            struct.pack_into("<I",hdr,16,zlib.crc32(hdr))
            put(here,hdr)
            put(entries,table)
        boot = bytearray(512)
        boot[:11] = b"\xeb\x58\x90MSDOS5.0"
        reserved, sectors = 32,1024
        struct.pack_into("<HBHBHHBHHHIIIHHIHH",boot,11,512,8,reserved,2,0,0,248,0,63,255,start,length,
                         sectors,0,0,2,1,6)
        struct.pack_into("<BBBI11s8s",boot,64,128,0,41,1234,b"M5TEST     ",b"FAT32   ")
        boot[510:] = b"\x55\xaa"
        info = bytearray(512)
        struct.pack_into("<I",info,0,0x41615252)
        struct.pack_into("<III",info,484,0x61417272,0xffffffff,0xffffffff)
        info[510:]=b"\x55\xaa"
        for copy in (0,6):
            put(start+copy,boot)
            put(start+copy+1,info)
        for copy in (0,sectors):
            put(start+reserved+copy,struct.pack("<6I",0xffffff8,0xfffffff,0xfffffff,5,0,0xfffffff))
        root = start+reserved+2*sectors
        put(root,struct.pack("<11sB14xHI",b"M5CHECK BIN",32,3,8192))
        put(root+8,marker[:4096])
        put(root+24,marker[4096:])
    return root
