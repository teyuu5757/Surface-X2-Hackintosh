# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Surface-only boot tree. The emulator may substitute just its interrupt map."""
import hashlib
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
from build_x1e_adt import adt_node
from surface_adt import build_surface_adt
from verify_stage1 import parse_adt


def make_tree(record, emulated=False, seed=None):
    if not record:
        raise ValueError("missing signed-code build record")
    base = build_surface_adt(seed)
    if emulated:
        sys.path.insert(0, str(ROOT / "tests/kernel"))
        from k27_full import virt_adt
        base = virt_adt(base)
    root = parse_adt(base)
    chosen = root["children"]["chosen"]
    memory = chosen["children"]["memory-map"]["props"]
    if set(memory) != {"name"}:
        raise ValueError("unexpected address in memory-map")
    memory.update(RAMDisk=bytes(16), TrustCache=bytes(16))
    chosen["props"].update({
        "osenvironment": b"main\0", "crypto-hash-method": b"sha2-384\0",
        "boot-manifest-hash": hashlib.sha384(record).digest(),
    })
    for name in ("manifest-properties", "asmb"):
        chosen["children"][name] = parse_adt(adt_node(name))

    def encode(node):
        props = node["props"].copy()
        name = props.pop("name").rstrip(b"\0").decode("ascii")
        return adt_node(name, props.items(), [encode(n) for n in node["children"].values()])

    return encode(root)


def check_tree(data, record, emulated=False):
    root = parse_adt(data)
    seed = root["children"]["chosen"]["props"]["random-seed"]
    if data != make_tree(record, emulated, seed):
        raise ValueError("not the expected Surface M3 boot tree")
