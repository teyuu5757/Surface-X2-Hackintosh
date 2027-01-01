# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
from pathlib import Path
import struct
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "kernel"))
from surface_adt import build_surface_adt, check_surface_adt, verify_vhe, GICD, WINDOW, CPUS
from verify_stage1 import parse_adt
from k27_full import virt_adt


class TreeTests(unittest.TestCase):
    def setUp(self):
        self.data = build_surface_adt(bytes(range(256)))

    def test_single_cpu(self):
        check_surface_adt(self.data, parse_adt)
        nodes = parse_adt(self.data)["children"]
        self.assertEqual(list(nodes["cpus"]["children"]), ["cpu0"])
        chosen = nodes["chosen"]["props"]
        self.assertEqual(chosen["dram-base"], bytes(8))
        self.assertEqual(chosen["dram-size"], bytes(8))
        self.assertEqual(chosen["darwinboot-memory-size"], struct.pack("<Q", WINDOW))
        self.assertEqual([mpidr for mpidr, _ in CPUS if mpidr >> 16 == 1][0], 0x10000)

    def test_virt_isolation(self):
        guest = virt_adt(self.data)
        with self.assertRaises(ValueError):
            check_surface_adt(guest, parse_adt)
        check_surface_adt(self.data, parse_adt)
        expected = parse_adt(self.data)
        bus = expected["children"]["arm-io"]
        bus["props"]["ranges"] = struct.pack("<3Q", 0, 0x08000000, 0xC0000)
        intc = bus["children"]["intc"]["props"]
        intc["reg"] = struct.pack("<4Q", 0, 0x10000, 0xA0000, 0x20000)
        intc["redistributor-stride"] = struct.pack("<Q", 0x20000)
        self.assertEqual(parse_adt(guest), expected)

    def test_corruption(self):
        slot = self.data.index(b"dram-base".ljust(32, b"\0")) + 36
        for data in (self.data[:-1], self.data + b"\0", self.data.replace(b"cpu0", b"cpu1"),
                     self.data.replace(b"dram-base", b"dram-size"),
                     self.data[:slot] + b"\1" + self.data[slot+1:],
                     self.data.replace(struct.pack("<Q", GICD), struct.pack("<Q", GICD + 65536)),
                     self.data.replace(b"smc\0", b"hvc\0")):
            self.assertNotEqual(data, self.data)
            with self.assertRaises(ValueError):
                check_surface_adt(data, parse_adt)

    def test_md0_slot_is_ephemeral(self):
        guest = virt_adt(self.data, ramdisk=True)
        tree = parse_adt(guest)
        mmap = tree["children"]["chosen"]["children"]["memory-map"]["props"]
        self.assertEqual(mmap.pop("RAMDisk"), bytes(16))
        self.assertEqual(tree, parse_adt(virt_adt(self.data)))
        with self.assertRaises(ValueError):
            virt_adt(guest, ramdisk=True)
        with self.assertRaises(ValueError):
            check_surface_adt(guest, parse_adt)

    def test_v13_entry(self):
        cpu = dict(currentEL=2, idAa64Mmfr1El1="0x1000110111312122", vh=1, gic=3,
                   hcrEl2="0x88000010", e2h=0, tge=1, vm=0)
        verify_vhe(cpu)
        verify_vhe(dict(cpu, hcrEl2="0x488000010", e2h=1))
        for change in ({"vh": 0}, {"currentEL": 1}, {"gic": 0}, {"idAa64Mmfr1El1": "0x0"},
                       {"e2h": 1}, {"tge": 0}, {"hcrEl2": "0x88000011", "vm": 1}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                verify_vhe(dict(cpu, **change))
        with self.assertRaises(ValueError):
            verify_vhe({"currentEL": 2})

    def test_seed(self):
        self.assertNotEqual(build_surface_adt(), build_surface_adt())
        for bad in (bytes(256), bytes(255)):
            with self.assertRaises(ValueError):
                build_surface_adt(bad)


if __name__ == "__main__":
    unittest.main()
