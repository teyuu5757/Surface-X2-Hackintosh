#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Single-CPU Apple Device Tree for Surface Pro 13-inch 12th Edition Snapdragon.

[measured] M0 MADT and M1 v1.1 agree on the ordered (MPIDR, GICR) pairs.
[inference] Advertise only the boot CPU's RD + SGI frames. Never extrapolate a
global redistributor span, RAM range, or performance classes from the snapshot.
"""
import argparse
import json
import os
from pathlib import Path
import struct

from build_x1e_adt import adt_node, cstr, empty_nvram_proxy, u32, u64

ROOT = Path(__file__).resolve().parents[1]
BOARD = "surface-pro-x2e"
SKU = "Surface_Pro_13in_12th_Ed_Snapdragon_2076"
COMPATIBLE = "microsoft,surface-pro-13-12-snapdragon"
OUTPUT = ROOT / "build/surface-m2/kernel-surface.macho.adt"
WINDOW = 4 << 30
COUNTER = 19_200_000
GICD = 0x17000000
GICR_STRIDE = 0x40000
CPUS = (
    (0x00000, 0x17080000), (0x00100, 0x170C0000), (0x00200, 0x17100000),
    (0x00300, 0x17140000), (0x00400, 0x17180000), (0x00500, 0x171C0000),
    (0x10000, 0x17200000), (0x10100, 0x17240000), (0x10200, 0x17280000),
    (0x10300, 0x172C0000), (0x10400, 0x17300000), (0x10500, 0x17340000),
)
BOOT, GICR = CPUS[0]
# [upstream] ArmCpu::mapGic requires a 64 KiB distributor and at least one
# 128 KiB RD/SGI pair. These sizes are not measurements of the complete GIC.
D_SIZE, R_SIZE = 0x10000, 0x20000


def require(ok, why):
    if not ok:
        raise ValueError(why)


def verify_vhe(cpu):
    """Check v1.3's raw EL2 registers against its decoded display fields."""
    fields = {"idAa64Mmfr1El1", "vh", "gic", "hcrEl2", "e2h", "tge", "vm"}
    require(cpu.get("currentEL") == 2 and fields <= cpu.keys(), "need an EL2 v1.3 snapshot")
    mmfr1, hcr = int(cpu["idAa64Mmfr1El1"], 0), int(cpu["hcrEl2"], 0)
    require(0 <= mmfr1 < 1 << 64 and 0 <= hcr < 1 << 64, "invalid 64-bit register")
    require((mmfr1 >> 8) & 15 == cpu["vh"] == 1 and cpu["gic"] in (1, 3),
            "missing VHE or unsupported GIC system-register interface")
    require(tuple((hcr >> bit) & 1 for bit in (34, 27, 0)) == (cpu["e2h"], cpu["tge"], cpu["vm"]),
            "HCR_EL2 decode mismatch")
    require(cpu["vm"] == 0, "firmware left stage 2 enabled")


def verify_measurements(m0, m1, gtdt=None, require_vhe=False):
    """Check the Windows inventory and an independently transcribed EFI run."""
    require(m0["system"]["sku"] == SKU, "wrong model or generation")
    expected = [p for p, _ in CPUS]
    apic = [t for t in m0["acpi"] if t["signature"] == "APIC"]
    require(len(apic) == 1 and [int(v, 0) for v in apic[0]["enabledMpidrs"]] == expected,
            "Windows MADT differs")
    c, a, g = m1["cpu"], m1["acpi"], m1["gop"]
    if require_vhe:
        verify_vhe(c)
        print(f'[OK] EL2 VH=1 E2H={c["e2h"]} TGE={c["tge"]} VM=0 GIC={c["gic"]}')
    require(c["currentEL"] in (1, 2) and c["cntfrqHz"] == COUNTER, "entry EL or CNTFRQ")
    require((int(c["bootMpidr"], 0) & 0xff00ffffff) == int(c["affinity"], 0) == BOOT, "boot MPIDR")
    mmfr = int(c["idAa64Mmfr0El1"], 0)
    require((mmfr >> 28) & 15 == c["tGran4"] == 0 and (mmfr & 15) == 4 and
            c["paBits"] == 44, "unexpected 4K granule or PA width")
    pairs = tuple((int(e["mpidr"], 0), int(e["gicr"], 0)) for e in a["gicc"])
    require(a["enabled"] == len(CPUS) and pairs == CPUS, "GICC MPIDR/GICR mismatch")
    require(int(a["gicd"]["base"], 0) == GICD and a["gicd"]["version"] == 4, "GICD mismatch")
    require(a["armBootFlags"] == 1 and a["psci"] == "SMC" and
            (a["nonSecurePhysicalTimerGsiv"], a["virtualTimerGsiv"]) == (30, 27), "PSCI or timer mismatch")
    if gtdt is not None:
        require(gtdt["schema"] == "surface-m2-gtdt/v1" and gtdt["length"] >= 80 and
                (gtdt["physical"], gtdt["virtual"], gtdt["nonSecureEl2"]) == (30, 27, 26),
                "GTDT and ArmCpu timer selection disagree")
    require(g["handle"] == "console" and g["format"] == "BGRX8" and
            (g["width"], g["height"]) == (2880, 1920) and g["width"] <= g["stridePixels"] and
            0 < g["stridePixels"] * 4 * g["height"] <= g["bytes"], "GOP geometry")
    fb = int(g["base"], 0)
    require(0 < fb and fb % 4096 == 0 and fb + g["bytes"] <= 1 << 39, "GOP range")
    runs = []
    for d in m1["memory"]["largestConventional"]:
        lo, hi = int(d["start"], 0), int(d["endExclusive"], 0)
        require(0 <= lo < hi <= 1 << 44 and lo % 4096 == hi % 4096 == 0 and
                hi - lo == d["sizeKiB"] * 1024, "invalid memory descriptor")
        require(hi <= fb or lo >= fb + g["bytes"], "GOP overlaps conventional RAM")
        require(all(hi <= start or lo >= end for start, end in runs), "overlapping RAM descriptors")
        runs.append((lo, hi))
    # A feasibility check only. The actual Mach-O bias and ownership are
    # established at AllocatePages time, not recorded in the device tree.
    block = 2 << 20
    require(any(hi <= 1 << 39 and hi - ((max(lo, WINDOW) + block - 1) & -block) >= WINDOW + 0x4000
                for lo, hi in runs), "no single 4 GiB high descriptor with the k27 link bias")
    if a["rejected"] == 1 and a.get("rejectedCause") == {"index": 2, "signature": "RGRT", "reason": "length"}:
        print("[INFO] M1 skipped oversized RGRT at XSDT #2. M2 does not consume it.")
    elif a["rejected"]:
        print(f'[OPEN] XSDT rejected {a["rejected"]} entries. Review the photograph before hardware tests.')


def build_surface_adt(seed=None):
    seed = os.urandom(256) if seed is None else seed
    require(len(seed) == 256 and any(seed), "invalid ADT seed")
    # DarwinBoot patches both zero slots after AllocatePages. No outside RAM, PCI,
    # firmware devices, machine identity, APFS or KC inputs.
    chosen = adt_node("chosen", [
        ("random-seed", seed), ("darwinboot-memory-size", u64(WINDOW)),
        ("dram-base", u64(0)), ("dram-size", u64(0)),
        *empty_nvram_proxy(), ("debug-enabled", u32(1)),
    ], [adt_node("memory-map")])
    cpu = adt_node("cpu0", [
        ("reg", u32(BOOT)), ("state", cstr("running")), ("device_type", cstr("cpu")),
        ("compatible", cstr("qcom,oryon")), ("timebase-frequency", u32(COUNTER)),
    ])
    intc = adt_node("intc", [
        ("compatible", cstr("arm,gic-v3")),
        ("reg", struct.pack("<4Q", 0, D_SIZE, GICR - GICD, R_SIZE)),
        ("redistributor-stride", u64(GICR_STRIDE)),
        ("#interrupt-cells", u32(4)), ("#address-cells", u32(0)), ("interrupt-controller", b""),
    ])
    bus = adt_node("arm-io", [
        ("device_type", cstr("arm-io")), ("#address-cells", u32(2)), ("#size-cells", u32(2)),
        ("ranges", struct.pack("<3Q", 0, GICD, GICR + R_SIZE - GICD)),
    ], [intc])
    return adt_node("device-tree", [
        ("compatible", cstr(COMPATIBLE)), ("model", cstr(SKU)), ("manufacturer", cstr("Microsoft")),
        ("#address-cells", u32(2)), ("#size-cells", u32(2)),
    ], [
        chosen, adt_node("cpus", children=[cpu]),
        adt_node("psci", [("compatible", cstr("arm,psci-1.0")), ("method", cstr("smc"))]),
        bus, adt_node("defaults", [("sleep-disabled", u32(1))]), adt_node("options"),
        adt_node("product", [("product-name", cstr("Surface Pro 13in 12th Ed Snapdragon"))]),
    ])


def check_surface_adt(data, parse):
    # Reject extra nodes, duplicate properties, stale addresses and a modified
    # profile, including changes hidden by a last-value-wins dictionary parser.
    if not __debug__:
        raise RuntimeError("verification needs Python assertions enabled")
    try:
        tree = parse(data)
        nodes = tree["children"]
        seed = nodes["chosen"]["props"]["random-seed"]
        require(data == build_surface_adt(seed), "non-canonical or unexpected Surface M2 ADT")
        cpus = nodes["cpus"]["children"]
        require(list(cpus) == ["cpu0"] and cpus["cpu0"]["props"]["reg"] == u32(0), "boot CPU")
        bus = nodes["arm-io"]
        base, phys, length = struct.unpack("<3Q", bus["props"]["ranges"])
        intc = bus["children"]["intc"]["props"]
        d, ds, r, rs = struct.unpack("<4Q", intc["reg"])
        require(base <= d < d + ds <= r < r + rs <= base + length and
                (phys + d - base, phys + r - base) == (GICD, GICR), "GIC outside bus")
    except (KeyError, AssertionError, struct.error) as exc:
        raise ValueError(f"malformed Surface ADT: {exc}") from exc


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--m0", type=Path)
    ap.add_argument("--m1", type=Path)
    ap.add_argument("--gtdt", type=Path, help="optional Surface M2 decoded GTDT JSON")
    ap.add_argument("--require-vhe", action="store_true", help="require an eligible EL2 v1.3 snapshot")
    ap.add_argument("--output", type=Path, default=OUTPUT)
    args = ap.parse_args()
    if bool(args.m0) != bool(args.m1) or ((args.gtdt or args.require_vhe) and not args.m0):
        ap.error("supply both --m0 and --m1, or neither for an offline build")
    if args.m0:
        verify_measurements(*(json.loads(p.read_text(encoding="utf-8-sig")) for p in (args.m0, args.m1, args.gtdt) if p),
                            require_vhe=args.require_vhe)
        print("[OK] Surface 2076 M0/M1, 12 MPIDR and GICR pairs, timer, GOP and high memory")
    from verify_stage1 import parse_adt
    data = build_surface_adt()
    check_surface_adt(data, parse_adt)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(data)
    print(f"[OK] {args.output} ({len(data)} bytes, 1 CPU, 4 GiB requested)")
