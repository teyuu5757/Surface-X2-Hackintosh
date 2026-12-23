# SPDX-License-Identifier: MIT
"""Sparse test-only USB GPT disk. No host devices, identities or system files."""
import struct
import uuid
import zlib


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
