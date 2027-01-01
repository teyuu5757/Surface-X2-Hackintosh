# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Admit only the two measured USB-C paths. An IORT stream alone is not a port."""
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
WORK = ROOT / "build/surface-m5"
PORTS = (("QCOM0F8B", r"\_SB.URS0", 0x0a600000, 0x1420),
         ("QCOM0F8C", r"\_SB.URS1", 0x0a800000, 0x1460))
SMMU = 0x15000000


def one(rows, field, expected):
    hits = [row for row in rows if row.get(field) == expected]
    if len(hits) != 1:
        raise ValueError(f"missing or ambiguous {field} for {expected}")
    return hits[0]


def port(data):
    if data.get("schema") != "surface-2076-usb/v1":
        raise ValueError("wrong USB report")
    disk, = data["external"]
    if disk.get("device") != "T5" or disk.get("sector") != 512:
        raise ValueError("expected one 512-byte T5")
    selected = None
    for i, (model, path, base, sid) in enumerate(PORTS):
        host = one(data["controllers"], "model", model)
        if host["errorCode"] or host["acpi"] != path:
            raise ValueError("invalid host")
        region, = host["memory"]
        if (int(region["start"], 16) != base or
                not base + 0xffff <= int(region["end"], 16) < base + 0x100000):
            raise ValueError("unmeasured register window")
        node = one(data["iort"], "path", path)
        route, = node["ids"]
        target = one(data["iort"], "offset", route["target"])
        if (node["type"] != 1 or node["bits"] != 40 or node["coherent"] != 0 or
                route["flags"] != 0 or route["span"] != 0 or int(route["output"], 16) != sid or
                target["type"] != 3 or int(target["base"], 16) != SMMU):
            raise ValueError("unverified DMA path")
        if disk["controller"] == model:
            selected = i
    if selected is None:
        raise ValueError("T5 is not attached to a measured USB-C host")
    return selected


def read(path):
    return port(json.loads(Path(path).read_text(encoding="utf-8-sig")))


def profile(options):
    if options.virt:
        return 2, WORK/"virt"
    if options.storage:
        data = json.loads(options.storage.read_text(encoding="utf-8-sig"))
        if port(data) != 0:
            raise ValueError("storage requires URS0")
        smmu = one(data["iort"],"base","0x15000000")
        if int(smmu.get("length","0"),16) != 0x100000:
            raise ValueError("wrong SMMU aperture")
        if getattr(options, "sam", False):
            if not getattr(options, "urs1", False):
                raise ValueError("SAM requires the dual-port desktop")
            return 3, WORK/"storage-urs1-sam"
        return 3, WORK/("storage-urs1" if getattr(options, "urs1", False) else "storage")
    return read(options.usb), WORK/"surface"


if __name__ == "__main__":
    import sys
    print("T5 connected to", PORTS[read(sys.argv[1])][1])
