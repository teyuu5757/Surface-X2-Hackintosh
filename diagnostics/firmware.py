#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Audit a locally extracted Surface Pro 12th Edition firmware set. No installation or device I/O."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import stat

# Public ADSP release digests, plus local measurements for the radio files in
# Microsoft's 26.091.14453.0 package. See docs/en/surface-m6.md for provenance.
ADSP = {
    "adsp_dtbs.elf": "03a76a8d9ed13cd904530880d7122f16cb81b63829c455e4af09d86ed69b3fe9",
    "adspr.jsn": "e9ba7199626b0c03f2ec02822d744f678ad567fe0625a28fe5f5908b7281e9db",
    "adsps.jsn": "19b1396b5e2c0d14fb8a4eb8e47181df7f62989f4af519b439cf0ee45a46f76e",
    "adspua.jsn": "d65dc1aedce2c1131da8ffaed7dcffc05cc9c58da491e0c39acb2ac5b3f4bc1d",
    "qcadsp8480.mbn": "f2d6dcb59218dbc1bf599af157f1de59ae04c8f1b0ac090f1f775c5f5631d351",
}
RADIO = {
    "hmtbtfw20.tlv": "7ee3f2b968d0616b67676a67e7c7e9de1e3fd0e4d4f96c5cc364650280563ad5",
    "hmtnv20.b105": "57c3cf985ff407606db950574daf639ca9f279bdd37675acccd7ad1d980761ef",
    "hmtnv20.b107": "57c3cf985ff407606db950574daf639ca9f279bdd37675acccd7ad1d980761ef",
    "hmtnv20.b108": "57c3cf985ff407606db950574daf639ca9f279bdd37675acccd7ad1d980761ef",
    "hmtnv20.b10f": "3af0e8c65c3f119a2380820a24af4979d5affc2751a22170ecd9f318e25e77ff",
    "hmtnv20.b112": "6cc9e4609bde5cba32460ecd691ed39bcf2de14d6ae59e501c9c9fc637c54b4b",
    "hmtnv20.b3b": "f0b2bd0050d1b8d935c9fad533352a9fbccccb47fafbd191d2044a8caacc4b7c",
    "wlanfw20.mbn": "510cb88d5bc6446a9039e0de7d150195478cba8f4b6284e00b65a43cf1712845",
}


def verified(directory, name, digest):
    """Open only fixed public filenames, bound input size and reject links."""
    try:
        fd = os.open(directory / name, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
        with os.fdopen(fd, "rb") as f:
            m = os.fstat(f.fileno())
            if not stat.S_ISREG(m.st_mode) or not 0 < m.st_size <= 32 << 20:
                return None
            data = f.read(m.st_size + 1)
    except OSError:
        return None
    if len(data) != m.st_size or sha256(data).hexdigest() != digest:
        return None
    if name.startswith("hmt"):
        if (len(data) < 20 or data[0] != (1 if name.endswith(".tlv") else 2) or
                int.from_bytes(data[1:4], "little") != len(data) - 4):
            return None
    return data


def inventory(directory):
    files = {}
    rom = None
    for name, digest in {**ADSP, **RADIO}.items():
        data = verified(directory, name, digest)
        files[name] = data is not None
        if name == "hmtbtfw20.tlv" and data is not None:
            rom = int.from_bytes(data[18:20], "little")
    return {"adsp_release_match": all(files[k] for k in ADSP),
            "wlan_windows_image_match": files["wlanfw20.mbn"],
            "bt_patch_rom": rom,
            "bt_variants": sorted(k for k in files if files[k] and k.startswith("hmtnv20.b")),
            "missing_or_changed": [k for k, ok in files.items() if not ok]}


def match(inv, boot):
    """An exact ROM/board candidate only. Do not infer from another boot or a generic .bin."""
    qca = boot.get("qca", {})
    if qca.get("version_reply") != "ok":
        return {"status": "unknown-rom"}
    if inv["bt_patch_rom"] != qca["rom"]:
        return {"status": "missing-patch-or-rom-mismatch"}
    if qca.get("board_reply") != "ok" or not qca.get("bid"):
        return {"status": "unknown-board"}
    name = "hmtnv20.b%02x" % qca["bid"]
    if name not in inv["bt_variants"]:
        return {"status": "missing-board-file"}
    return {"status": "candidate", "name": name}


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory", type=Path)
    result = inventory(p.parse_args().directory)
    print(json.dumps(result, indent=2))
    raise SystemExit(int(bool(result["missing_or_changed"])))
