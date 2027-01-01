#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Check an offline Virtualization.framework disk, never a physical drive.
Return the exact Apple volume group and System volume, not host disk numbers.
"""
import argparse
import contextlib
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import stat
import struct
import subprocess as sp
import tempfile
from uuid import UUID
import zlib

ISC = UUID("69646961-6700-11AA-AA11-00306543ECAC")
APFS = UUID("7C3457EF-0000-11AA-AA11-00306543ECAC")


def unique(values):
    result, = values
    return result


def guid(raw):
    value = UUID(str(raw))
    if not value.int:
        raise ValueError("zero volume identity")
    return str(value).upper()


SNAPSHOT = re.compile(r"com\.apple\.os\.update-[0-9A-F]{64}")


def snapshot_name(info, snapshots):
    if info.get("Sealed") not in ("Yes", True):
        raise ValueError("require a sealed System volume")
    candidate = unique(s for s in snapshots if s.get("Purgeable") is False and
                       SNAPSHOT.fullmatch(s.get("SnapshotName", "")))
    return candidate["SnapshotName"]


def boot_manifest(base, boot):
    # Read the installer-selected entry from this Preboot volume only.
    # Leave the signed firmware and the APFS seal unchanged.
    directory = base / guid(boot) / "boot"
    active = directory / "active"
    if base.resolve() not in active.resolve().parents or active.stat().st_size != 96:
        raise ValueError("invalid Preboot selector")
    token = active.read_text(encoding="ascii")
    if not re.fullmatch(r"[0-9A-Fa-f]{96}", token):
        raise ValueError("unexpected boot manifest name")
    firmware = directory / token / "usr/standalone/firmware"
    for name in ("iBoot.img4", "root_hash.img4", "devicetree.img4"):
        item = firmware/name
        if base.resolve() not in item.resolve().parents or not item.is_file() or not item.stat().st_size:
            raise ValueError("incomplete Preboot firmware")
    blob = firmware / "root_hash.img4"
    if not 0 < blob.stat().st_size <= 65536:
        raise ValueError("unexpected root hash image size")
    return token, blob.read_bytes()


def root_parts(blob, name, active):
    """Split the installer IMG4 for the firmware handoff. APFS authenticates it."""
    if not SNAPSHOT.fullmatch(name) or not 0 < len(blob) <= 65536:
        raise ValueError("invalid root image")

    def field(pos, limit, tag, text=None):
        if pos + 2 > limit or blob[pos] != tag:
            raise ValueError("bad root image structure")
        length = blob[pos + 1]
        pos += 2
        if length >= 128:
            n = length & 127
            if not 1 <= n <= 3 or pos + n > limit or not blob[pos]:
                raise ValueError("bad root image length")
            length = int.from_bytes(blob[pos:pos+n], "big")
            if length < 128:
                raise ValueError("noncanonical length")
            pos += n
        end = pos + length
        if end > limit or (text is not None and blob[pos:end] != text):
            raise ValueError("unexpected root image field")
        return pos, end

    start, end = field(0, len(blob), 0x30)
    _, payload = field(start, end, 0x16, b"IMG4")
    p, after = field(payload, end, 0x30)
    _, p = field(p, after, 0x16, b"IM4P")
    _, p = field(p, after, 0x16, b"isys")
    _, p = field(p, after, 0x16)
    a, b = field(p, after, 4)
    auth = blob[a:b]
    m, finish = field(after, end, 0xa0)
    m0, m1 = field(m, finish, 0x30)
    field(m0, m1, 0x16, b"IM4M")
    manifest = blob[m:m1]
    digest = hashlib.sha384(blob[payload:after]).digest()
    if (end != len(blob) or b != after or finish != end or m1 != finish or
            len(auth) != 208 or bytes.fromhex(name.rsplit("-", 1)[1]) not in auth or
            hashlib.sha384(manifest).digest() != bytes.fromhex(active) or digest not in manifest):
        raise ValueError("root hash, snapshot or boot manifest do not match")
    return auth, digest, manifest


def layout(f, size, sector, *, partition_ids=False):
    if size % sector or size < 68 * sector:
        raise ValueError("invalid image length")
    end = size // sector - 1

    def get(lba, n=1):
        if not (0 <= lba <= end and 1 <= n <= 256 and lba+n <= end+1):
            raise ValueError("GPT read outside image")
        f.seek(lba*sector)
        d=f.read(sector*n)
        if len(d)!=sector*n:
            raise ValueError("short read")
        return d

    def header(lba,other):
        h=bytearray(get(lba))
        magic,rev,n,crc,reserved,cur,alt,first,last,disk,ent,count,stride,tablecrc=struct.unpack_from("<8sIIII4Q16sQIII",h)
        if (magic!=b"EFI PART" or rev!=65536 or not 92<=n<=sector or reserved or
            (lba,other)!=(cur,alt) or stride!=128 or not 1<=count<=1024 or not any(disk)):
            raise ValueError("unexpected GPT")
        h[16:20]=bytes(4)
        if zlib.crc32(h[:n]) != crc:
            raise ValueError("bad GPT header CRC")
        blocks=(count*stride+sector-1)//sector
        if ent!=(2 if lba==1 else end-blocks) or not 2+blocks <= first <= last < end-blocks:
            raise ValueError("bad GPT table bounds")
        table=get(ent,blocks)[:count*stride]
        if zlib.crc32(table)!=tablecrc:
            raise ValueError("bad GPT entry CRC")
        return first,last,disk,table

    main=header(1,end)
    if main!=header(end,1):
        raise ValueError("GPT copies disagree")
    first,last,_,table=main
    parts=[]
    identities=set()
    for offset in range(0,len(table),128):
        kind,part,lo,hi=struct.unpack_from("<16s16sQQ",table,offset)
        if not any(kind):
            continue
        if not first<=lo<=hi<=last or not any(part) or part in identities or any(
                lo<=r[2] and hi>=r[1] for r in parts):
            raise ValueError("unsafe GPT partition layout")
        identities.add(part)
        parts.append((UUID(bytes_le=kind),lo,hi,offset//128+1,UUID(bytes_le=part)))
    result={}
    for role,kind in [("isc",ISC),("system",APFS)]:
        _,a,b,index,partition=unique(r for r in parts if r[0]==kind)
        block=get(a,4096//sector)
        blocksize,blocks=struct.unpack_from("<IQ",block,36)
        if (block[32:36]!=b"NXSB" or blocksize!=4096 or not blocks or
                blocks*4096>(b-a+1)*sector):
            raise ValueError("bad APFS container")
        result[role]=dict(offset=a*sector, size=(b-a+1)*sector,index=index,
            container=guid(UUID(bytes=block[72:88])))
        if partition_ids:
            result[role]["partition"]=guid(partition)
    if result["isc"]["container"]==result["system"]["container"]:
        raise ValueError("duplicate containers")
    return result


def inspect(path, *, partition_ids=False):
    if path.is_symlink() or not stat.S_ISREG(path.stat().st_mode):
        raise ValueError("only plain files")
    with path.open("rb") as f:
        size=os.fstat(f.fileno()).st_size
        sectors=[]
        for sector in (512,4096):
            f.seek(sector)
            if f.read(8)==b"EFI PART":
                sectors.append(sector)
        sector=unique(sectors)
        return {"sector":sector, **layout(f,size,sector,partition_ids=partition_ids)}


def plist(*args):
    return plistlib.loads(sp.check_output(args))


def volume_group(containers,expected,physical):
    container=unique(c for c in containers if guid(c["APFSContainerUUID"])==expected)
    store=unique(container["PhysicalStores"])
    if store["DeviceIdentifier"]!=physical:
        raise ValueError("APFS is not on the attached image")
    roles={}
    for role in ("System","Data","Preboot"):
        volume=unique(v for v in container["Volumes"] if role in v.get("Roles",[]))
        if volume.get("Locked") or volume.get("FileVault"):
            raise ValueError("unavailable volume")
        roles[role]=volume
    system,data=roles["System"],roles["Data"]
    boot=guid(system["VolumeGroupUUID"])
    root=guid(system["APFSVolumeUUID"])
    if boot != guid(data["VolumeGroupUUID"]) or root==boot or root==guid(data["APFSVolumeUUID"]):
        raise ValueError("ambiguous System/Data volume group")
    return root,boot,roles


@contextlib.contextmanager
def readonly(path,sector):
    attached=plist("hdiutil","attach","-readonly","-nomount","-noverify","-plist",
        "-imagekey","diskimage-class=CRawDiskImage","-blocksize",str(sector),str(path.resolve()))
    whole=unique(e["dev-entry"] for e in attached["system-entities"]
                 if e.get("content-hint")=="GUID_partition_scheme")
    if not re.fullmatch(r"/dev/disk[0-9]+",whole):
        raise ValueError("unexpected attachment")
    try:
        yield whole[5:]
    finally:
        sp.run(["hdiutil","detach",whole],check=True,stdout=sp.DEVNULL)


def attached_group(whole,report):
    containers=plist("diskutil","apfs","list","-plist")["Containers"]
    def stores(key):
        return whole+"s"+str(report[key]["index"])
    # The physical T5 and its source image share container IDs. Scope all
    # lookups to the two stores on the image that hdiutil just attached.
    targets = {stores("isc"), stores("system")}
    containers = [c for c in containers if any(
        s["DeviceIdentifier"] in targets for s in c.get("PhysicalStores", []))]
    isc=unique(c for c in containers if guid(c["APFSContainerUUID"])==report["isc"]["container"])
    if unique(isc["PhysicalStores"])["DeviceIdentifier"] != stores("isc"):
        raise ValueError("unrelated iSC")
    names={v["Name"] for v in isc["Volumes"]}
    if not {"iSCPreboot","xART","Hardware"}<=names:
        raise ValueError("incomplete iSC")
    candidate=unique(c for c in containers if guid(c["APFSContainerUUID"])==report["system"]["container"])
    if unique(candidate["PhysicalStores"])["DeviceIdentifier"]!=stores("system"):
        raise ValueError("unexpected system store")
    for v in candidate["Volumes"]:
        if not {"System","Data"}.intersection(v.get("Roles",[])):
            continue
        meta=plist("diskutil","info","-plist",v["DeviceIdentifier"])
        if guid(meta["VolumeUUID"])!=guid(v["APFSVolumeUUID"]):
            raise ValueError("volume changed during enumeration")
        v["VolumeGroupUUID"]=meta["APFSVolumeGroupID"]
    return volume_group(containers,report["system"]["container"],stores("system"))


def resolve(path,report):
    with readonly(path,report["sector"]) as whole:
        root,boot,roles=attached_group(whole,report)
        report.update(root=root,boot=boot)
        for role in ("System","Preboot"):
            dev=roles[role]["DeviceIdentifier"]
            if not re.fullmatch(r"disk\d+s\d+",dev):
                raise ValueError("bad volume identifier")
            with tempfile.TemporaryDirectory() as mp:
                sp.run(["diskutil","mount","readOnly","-mountPoint",mp,dev],check=True,stdout=sp.DEVNULL)
                try:
                    base=Path(mp)
                    if role=="System":
                        report["snapshot"]=snapshot_name(plist("diskutil","info","-plist",dev),
                            plist("diskutil","apfs","listSnapshots","-plist",dev)["Snapshots"])
                        version=plistlib.loads((base/"System/Library/CoreServices/SystemVersion.plist").read_bytes())
                        if version["ProductBuildVersion"] not in ("26C60","26C62") or version["ProductVersion"]!="27.3":
                            raise ValueError("wrong OS build")
                        for rel in ("sbin/launchd","usr/lib/dyld","System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/Resources/WindowServer"):
                            p=base/rel
                            if base.resolve() not in p.resolve().parents or not p.is_file():
                                raise ValueError("missing system executable: "+rel)
                        report["build"]=version["ProductBuildVersion"]
                    else:
                        report["manifest"],auth=boot_manifest(base,boot)
                        root_parts(auth,report["snapshot"],report["manifest"])
                        report["auth"]=hashlib.sha256(auth).hexdigest()
                        if not (base/boot).is_dir() or not (base/boot/"cryptex1/current").is_dir():
                            raise ValueError("missing matching Preboot cryptex")
                finally:
                    sp.run(["diskutil","unmount",dev],check=True,stdout=sp.DEVNULL)
    return auth


def check_cache(path):
    data=path.read_bytes()
    if len(data)<16 or struct.unpack_from("<I",data)[0]!=3:
        raise ValueError("three trust cache modules expected")
    offsets=[*struct.unpack_from("<III",data,4),len(data)]
    if offsets[0]!=16:
        raise ValueError("bad module offset")
    total=0
    for a,b in zip(offsets,offsets[1:]):
        if not a+24<=b<=len(data):
            raise ValueError("bad module bounds")
        version,_,n=struct.unpack_from("<I16sI",data,a)
        if version not in (1,2) or not n or b-a!=24+n*(24 if version==2 else 22):
            raise ValueError("bad trust cache payload")
        total+=n
    return hashlib.sha256(data).hexdigest(),total


if __name__=="__main__":
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("image",type=Path)
    ap.add_argument("ipsw",type=Path)
    ap.add_argument("output",type=Path)
    ns=ap.parse_args()
    os.umask(0o077)
    report=inspect(ns.image)
    auth=resolve(ns.image,report)
    import zipfile
    with zipfile.ZipFile(ns.ipsw) as z:
        manifest=plistlib.loads(z.read("BuildManifest.plist"))
        if manifest["ProductBuildVersion"]!=report["build"]:
            raise ValueError("system disk and IPSW differ")
    ns.output.mkdir(mode=0o700)
    (ns.output/"root_hash.img4").write_bytes(auth)
    cache=ns.output/"system.trustcache"
    sp.run([os.sys.executable,Path(__file__).resolve().parents[1]/"userspace/build-trustcache.py",
            "--ipsw",ns.ipsw,"--device-class","vma2macosap","--out",cache],check=True)
    report["cache"],report["entries"]=check_cache(cache)
    (ns.output/"volumes.json").write_text(json.dumps(report,indent=2)+"\n")
    print("Verified",report["build"],"GPT, iSC, System, Data, Preboot and trust caches")
