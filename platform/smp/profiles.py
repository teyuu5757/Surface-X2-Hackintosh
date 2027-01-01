# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""One immutable mapping from menu selection to CPUs, affinity and owned memory."""
from pathlib import Path
import struct
import sys
from typing import NamedTuple

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
WORK = ROOT / "build/surface-m4"
sys.path[:0] = [str(ROOT / folder) for folder in
                ("installer", "userspace", "kernel")]
from build_x1e_adt import adt_node, u32, u64, cstr
from surface_adt import CPUS, GICR, GICD, GICR_STRIDE, D_SIZE, R_SIZE
from surface_tree import make_tree
from verify_stage1 import parse_adt


class Profile(NamedTuple):
    tag: str
    cores: tuple
    gib: int
    title: str

    @property
    def args(self):
        return f"-v cpus={len(self.cores)} sheng-smp=1 surface-m2=2 rd=md0 surface-m4={self.tag} m4-gib={self.gib} vm_compression_limit=8388608"

    @property
    def suffix(self):
        return f".{self.tag}.adt"


ALL = tuple(range(12))
PROFILES = (
    Profile("a", (0, 1), 4, "2 CPUs same group"),
    Profile("b", (0, 6), 4, "2 CPUs across groups"),
    Profile("c", (0, 1, 2, 3, 6, 7, 8, 9), 4, "8 CPUs (4 + 4)"),
    Profile("d", ALL, 4, "12 CPUs"),
    Profile("e", ALL, 8, "12 CPUs"),
    Profile("f", ALL, 12, "12 CPUs"),
)


def topology(p, virt=False):
    if p not in PROFILES:
        raise ValueError("unknown M4 configuration")
    return tuple((i if virt else CPUS[c][0], CPUS[c][0] >> 16, (CPUS[c][0] >> 8) & 255)
                 for i, c in enumerate(p.cores))


def tree(p, record, virt=False, seed=None):
    nodes = parse_adt(make_tree(record, seed=seed))
    children = nodes["children"]
    chosen = children["chosen"]["props"]
    chosen["darwinboot-memory-size"] = u64(p.gib << 30)
    template = children["cpus"]["children"]["cpu0"]["props"].copy()
    cpus = {}
    for i, (mpidr, cluster, core) in enumerate(topology(p, virt)):
        name = f"cpu{i}"
        props = dict(template, name=cstr(name), reg=u32(mpidr), state=cstr("waiting" if i else "running"))
        props.update({"die-cluster-id": u32(cluster), "cluster-core-id": u32(core)})
        cpus[name] = {"props": props, "children": {}}
    children["cpus"]["children"] = cpus
    bus = children["arm-io"]
    intc = bus["children"]["intc"]["props"]
    dist, rd, stride = (0x08000000, 0x080A0000, 0x40000) if virt else (GICD, GICR, GICR_STRIDE)
    last = len(cpus) - 1 if virt else max(p.cores)
    if not virt and any(rd + i * stride != CPUS[i][1] for i in range(last + 1)):
        raise ValueError("unverified redistributor span")
    span = last * stride + R_SIZE
    bus["props"]["ranges"] = struct.pack("<3Q", 0, dist, rd + span - dist)
    intc["reg"] = struct.pack("<4Q", 0, D_SIZE, rd - dist, span)
    intc["redistributor-stride"] = u64(stride)

    def encode(node):
        props = node["props"].copy()
        name = props.pop("name").rstrip(b"\0").decode("ascii")
        return adt_node(name, props.items(), [encode(n) for n in node["children"].values()])

    return encode(nodes)


def check_tree(data, p, record, virt=False):
    seed = parse_adt(data)["children"]["chosen"]["props"]["random-seed"]
    if data != tree(p, record, virt, seed):
        raise ValueError("M4 profile or hardware map mismatch")
