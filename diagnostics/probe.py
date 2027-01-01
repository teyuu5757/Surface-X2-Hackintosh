#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Decode private M6.6 snapshots and join only records from the same boot."""
import argparse
import json
import os
from pathlib import Path
import re
import stat
import struct
import zlib

SIZE = 1024
SLOTS = 16
MAGIC = 0x31474F4C363653
HEADER = b"SURFACE-2076-M66-V1".ljust(SIZE, b"\0")
EMPTY = HEADER + bytes(SIZE*SLOTS)
RESULT = ("skipped", "route-unconfirmed", "endpoint-unconfirmed", "memory-map-unavailable",
          "mmio-unconfirmed", "inactive-or-error", "stream-config", "parent-unreadable",
          "leaf-unavailable", "ste-unreadable", "other-translation", "unsupported-format",
          "no-pool", "table-unreadable", "unmapped", "invalid-descriptor", "permission-or-attribute",
          "different-output", "budget", "changed-during-read", "identity-observed")
FILE = ("verified", "no-status", "not-target-usb", "open", "allocation", "size-or-marker",
        "write", "flush", "readback", "close")
# One source of truth for word order. An incompatible layout needs a new signature.
SCHEMA = (Path(__file__).resolve().parents[1] / "platform/handoff/ProbeRecord.h").read_text()
FIELDS = tuple(re.findall(r"M66_([a-z0-9_]+)", SCHEMA.split("enum M66Field {")[1].split("M66_end")[0]))


def parent_span(r):
    # ProbePath.h reads a two-level L1STD before it can reject a missing
    # leaf. A zero descriptor in that branch is evidence, not missing data.
    if (r["strcfg"] >> 16) & 3 != 1 or not r["mmio_checked"]:
        return None
    if r["ste_read"] or RESULT[r["result"]] in ("leaf-unavailable", "ste-unreadable"):
        return r["parent"] & 31
    return None


def read_file(path, size):
    fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    with os.fdopen(fd, "rb") as f:
        st = os.fstat(fd)
        if not stat.S_ISREG(st.st_mode) or st.st_size != size:
            raise ValueError("invalid file type or length")
        raw = f.read(size+1)
        if len(raw) != size:
            raise ValueError("short or changing file")
        return raw


def decode(raw, phase):
    if len(raw) != SIZE:
        raise ValueError("record size")
    words = struct.unpack("<128Q", raw)
    r = dict(zip(FIELDS, words))
    if (r["magic"] != MAGIC or r["phase"] != phase or not 0 < r["session"] <= 0xffffffff
            or words[127] != zlib.crc32(raw[:1016]) or any(words[len(FIELDS):127])
            or r["result"] >= len(RESULT) or r["file_result"] >= len(FILE)
            or r["sequence"] > 0xffffffff):
        raise ValueError("record signature, schema, phase or checksum")
    r["crc"] = words[127]
    return r


def slots(raw):
    if len(raw) != len(EMPTY) or raw[:SIZE] != HEADER:
        raise ValueError("invalid FAT log header")
    valid, damaged = [], []
    for slot in range(SLOTS):
        block = raw[(slot+1)*SIZE:(slot+2)*SIZE]
        if not any(block):
            continue
        try:
            r = decode(block, 1)
            if not r["sequence"] or (r["sequence"]-1) % SLOTS != slot:
                raise ValueError("slot mismatch")
            valid.append(r)
        except ValueError:
            damaged.append(slot)
    return sorted(valid, key=lambda r: r["sequence"]), damaged


def describe(r, raw=False):
    if not r:
        return None
    valid = r["mmio_checked"] and r["idr0"] != 0xffffffff
    s2 = r["ste_read"] and r["ste0"] & 15 == 13
    facts = dict(result=RESULT[r["result"]], elapsed_us=r["elapsed_us"], el=r["el"],
                 atos=bool(r["idr0"] & (1 << 15)) if valid else None,
                 parent_span=parent_span(r), ste_mode=(r["ste0"] & 15) if r["ste_read"] else None,
                 stable=bool(r["stable"]) if valid else None,
                 root_size=r["root_bytes"] if s2 else None,
                 root_types=[r["root_kind"], r["root_last_kind"]] if r["root_pages"] else None,
                 fault_reason=r["fault_reason"] or None,
                 fault_kind=r["fault_kind"] if r["fault_reason"] else None,
                 pool_mib=r["pool_bytes"] >> 20,
                 identity_bytes=r["checked"] if r["stable"] and (r["checked"] or r["l1"]) else None)
    if r["phase"] == 1 and r["root_pages"]:
        facts["cpu_translations"] = [not bool(r[k] & 1) for k in ("root_par", "root_last_par")]
    if r["phase"] == 2:
        facts.update(fat=FILE[r["file_result"]], fat_us=r["file_us"], handoff=bool(r["sealed"]),
                     final_attempt=r["final_attempt"], final_root_type=r["final_root_kind"]
                     if r["final_root_span"] else None)
    if r["iort_policy"] or r["exit_info"] or r["revision"]:
        facts["firmware_revision_raw"]=hex(r["revision"])
        facts["route_policy"]={0:"unknown",1:"unique",2:"rmr",3:"ambiguous",4:"duplicate"}.get(
            r["iort_policy"],"invalid")
    if r["bridge_read"]&16:
        facts["root_command"]=(r["bridge_read"]>>1)&7
    if r["phase"]==1 and r["mmio_checked"]==3:
        facts.update(event_page=1, event_producer=r["cursors"]&0xffffffff,
                     event_consumer=r["cursors"]>>32)
    if r["phase"]==2 and r["exit_info"]:
        edges=[]
        for i in range(6):
            if not r["exit_info"]&(1<<i):
                continue
            packed=(r["edges"]>>(8*i))&255
            mode=packed&31
            edges.append(dict(attempt=i//2+1,point=("before","retry","success","failed")[packed>>6],
                stream={1:"unavailable",2:"no-leaf",3:"parent-denied",4:"leaf-denied",
                        5:"other",29:"stage-2-only"}.get(mode,"ste" if mode>=16 else "unknown"),
                ste_mode=mode-16 if mode>=16 else None,
                producer=(r["cursors"]>>(9*i))&511 if mode!=1 else None,
                idle=not bool(packed&32) if mode!=1 else None))
        facts.update(exit_samples=edges,exit_sampling_us=r["exit_info"]>>32)
    if raw:
        facts["local_words"] = {key: hex(value) for key, value in r.items()}
    return facts


def compare(efi, kernel):
    if not efi or not kernel:
        return None
    fields = []
    if efi["device"] and kernel["device"]:
        # SamBoot captures 10 endpoint Link Status bits, Radio reads the
        # root port's whole register. Only compare speed and lane count.
        fields += "segment rid device command pm bar_lo bar_hi".split()
    if efi["bridge_read"] and kernel["bridge_read"]:
        fields += "bridge buses mem prefetch prefetch_base_hi prefetch_limit_hi".split()
    if efi["mmio_checked"] and kernel["mmio_checked"]:
        fields += "idr0 idr1 idr5 cr0 ack gbpa gerror gerrorn strtab strcfg cmdq producer consumer".split()
    if parent_span(efi) is not None and parent_span(kernel) is not None:
        fields.append("parent")
    if efi["ste_read"] and kernel["ste_read"]:
        fields += "ste_address ste0 ste1 ste2 ste3 ste4 ste5 ste6 ste7 root root_bytes".split()
    if efi["pool_bytes"] and kernel["pool_bytes"]:
        fields += ["pool", "pool_bytes"]
    same_root = bool(efi["root"] and efi["root"] == kernel["root"])
    link = ((efi["link"] ^ kernel["link"]) & 0x3ff) if efi["link"] and kernel["link"] else None
    return dict(compared=fields, changed=[k for k in fields if efi[k] != kernel[k]],
                link_speed_or_width_changed=bool(link) if link is not None else None,
                same_stage2_root=same_root if efi["root"] and kernel["root"] else None,
                root_type_changed=efi["root_kind"] != kernel["final_root_kind"]
                if same_root and efi["root_pages"] and kernel["final_root_span"] else None)


def read_pair(block, disk):
    k = decode(block[SIZE:], 2)
    key = k["session"], k["efi_crc"]
    f = disk.get(key)
    mirror = None
    if any(block[:SIZE]):
        mirror = decode(block[:SIZE], 1)
        if key != (mirror["session"], mirror["crc"]) or k["sequence"] != mirror["sequence"]:
            raise ValueError("cross-boot mirror")
    if f and mirror and f != mirror:
        raise ValueError("FAT and mirror disagree")
    return f or mirror, k, bool(mirror)


def collect(fat=None, data=None, raw=False):
    disk, damaged, issues, boots = {}, [], [], []
    if fat:
        for part in (fat, fat/"SURFLOG"):
            if part.is_symlink():
                raise ValueError("symlink in FAT path")
        rows, damaged = slots(read_file(fat/"SURFLOG/M66.BIN", len(EMPTY)))
        disk = {(r["session"], r["crc"]): r for r in rows}
    if data:
        path = data
        for name in ("private", "var", "log"):
            path /= name
            if path.is_symlink() or not path.is_dir():
                raise ValueError("invalid Data log directory")
        # rc14: after the 64 two-digit names, four digits (Journal.h).
        for f in sorted(path.glob("surface-m66-[0-9][0-9].bin")) + sorted(path.glob("surface-m66-[0-9][0-9][0-9][0-9].bin")) + sorted(path.glob("surface-radio-*.bin"), key=lambda f: [int(n) for n in re.findall(r"\d+", f.name)]):
            try:
                e, k, mirror = read_pair(read_file(f, SIZE*2), disk)
                from_fat = disk.pop((k["session"], k["efi_crc"]), None) is not None
                boots.append(dict(data=f.name, token=k["session"], fat_match=from_fat, mirror=mirror,
                                  efi=describe(e, raw), kernel=describe(k, raw), delta=compare(e, k)))
            except (ValueError, OSError) as error:
                issues.append(dict(file=f.name, error=str(error) if isinstance(error, ValueError) else error.errno))
    for e in disk.values():
        boots.append(dict(fat_sequence=e["sequence"], token=e["session"], efi=describe(e, raw), kernel=None))
    return dict(boots=boots, damaged_slots=damaged, rejected=issues)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fat", type=Path, help="read-only external ESP mount")
    parser.add_argument("--data", type=Path, help="read-only Data mount containing private/var/log")
    parser.add_argument("--raw", action="store_true", help="include private physical addresses locally")
    args = parser.parse_args()
    if not (args.fat or args.data):
        parser.error("provide --fat and/or --data")
    print(json.dumps(collect(args.fat, args.data, args.raw), indent=2))
