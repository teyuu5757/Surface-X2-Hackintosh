# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Offline M4 tests. Synthetic data only. No firmware or KC input needed."""
from pathlib import Path
import struct
import subprocess as sp
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path[:0] = [str(Path(__file__).resolve().parents[2] / folder) for folder in ("platform/smp", "installer", "userspace", "kernel")]
from profiles import PROFILES, CPUS, GICD, GICR, GICR_STRIDE, tree, check_tree, parse_adt, topology
import diagnostic
from run_qemu import check_result, check_cpus, result_rows

SEED = bytes(range(256))
RECORD = b"synthetic record"


class ProfileTests(unittest.TestCase):
    def test_menu(self):
        data = diagnostic.CONFIG
        self.assertTrue(data.startswith(diagnostic.m3.CONFIG))
        self.assertEqual(data.count(b"[[entry]]"), 9)
        self.assertIn(b'default = "m1"', data)
        self.assertEqual(data.count(b'path = "m4.kc"'), 6)
        self.assertEqual(data.count(b'initrd = "m4.img"'), 6)
        self.assertEqual([(len(p.cores), p.gib) for p in PROFILES],
                         [(2, 4), (2, 4), (8, 4), (12, 4), (12, 8), (12, 12)])
        for p in PROFILES:
            self.assertEqual(data.count(p.args.encode()), 1)
            self.assertIn("vm_compression_limit=8388608", p.args)       # 32 GB (surface-desktop/0008)

    def test_hardware(self):
        self.assertEqual(PROFILES[0].cores, (0, 1))
        self.assertEqual(PROFILES[1].cores, (0, 6))
        self.assertEqual(PROFILES[2].cores, (0, 1, 2, 3, 6, 7, 8, 9))
        for p in PROFILES:
            with self.subTest(profile=p.tag):
                data = tree(p, RECORD, seed=SEED)
                check_tree(data, p, RECORD)
                root = parse_adt(data)["children"]
                self.assertEqual(root["psci"]["props"]["method"], b"smc\0")
                cpus = root["cpus"]["children"]
                self.assertEqual(len(cpus), len(p.cores))
                for i, physical in enumerate(p.cores):
                    props = cpus[f"cpu{i}"]["props"]
                    self.assertEqual(props["reg"], struct.pack("<I", CPUS[physical][0]))
                    self.assertEqual(props["state"], b"waiting\0" if i else b"running\0")
                    self.assertEqual(props["die-cluster-id"], struct.pack("<I", physical // 6))
                    self.assertEqual(props["cluster-core-id"], struct.pack("<I", physical % 6))
                self.assertEqual(len(set(aff for aff, _, _ in topology(p))), len(p.cores))

    def test_redistributor_span(self):
        for p in PROFILES:
            bus = parse_adt(tree(p, RECORD, seed=SEED))["children"]["arm-io"]
            intc = bus["children"]["intc"]["props"]
            _, length, offset, span = struct.unpack("<4Q", intc["reg"])
            self.assertEqual(length, 65536)
            self.assertEqual(offset + GICD, GICR)
            self.assertEqual(GICR + span, CPUS[max(p.cores)][1] + 0x20000)
            self.assertEqual(intc["redistributor-stride"], struct.pack("<Q", GICR_STRIDE))
            self.assertEqual(struct.unpack("<3Q", bus["props"]["ranges"]), (0, GICD, offset + span))

    def test_memory_slots(self):
        for p in PROFILES:
            chosen = parse_adt(tree(p, RECORD, seed=SEED))["children"]["chosen"]
            props = chosen["props"]
            self.assertEqual(props["darwinboot-memory-size"], struct.pack("<Q", p.gib << 30))
            for name in ("dram-base", "dram-size"):
                self.assertEqual(props[name], bytes(8))
            slots = chosen["children"]["memory-map"]["props"]
            self.assertEqual(set(slots), {"name", "RAMDisk", "TrustCache"})
            self.assertEqual(slots["RAMDisk"], bytes(16))
            self.assertEqual(slots["TrustCache"], bytes(16))

    def test_swap_or_change_build(self):
        a, b = PROFILES[:2]
        with self.assertRaises(ValueError):
            check_tree(tree(a, RECORD), b, RECORD)
        with self.assertRaises(ValueError):
            check_tree(tree(a, RECORD), a, RECORD + b"!")

    def test_invalid_profile(self):
        with self.assertRaises(ValueError):
            topology(PROFILES[0]._replace(cores=(0, 0)))

    def test_virt_never_staged(self):
        for p in PROFILES:
            virt = tree(p, RECORD, virt=True, seed=SEED)
            check_tree(virt, p, RECORD, virt=True)
            with self.assertRaises(ValueError):
                check_tree(virt, p, RECORD)
            self.assertEqual([a for a, _, _ in topology(p, True)], list(range(len(p.cores))))

    def test_loader(self):
        marker = ["SURFACE-M4 before EBS", "SURFACE-M4 read-only md0"]
        for p in PROFILES:
            marker.extend([p.args + "\0", p.suffix + "\0"])
        disk, module = b"disk-data", b"module-data"
        driver = disk + module + "".join(marker).encode("utf-16-le")
        diagnostic.check_loader(driver, disk, module)
        for bad in (driver + module, driver + disk, driver[:-3], driver.replace(module, b"!")):
            with self.assertRaises(ValueError):
                diagnostic.check_loader(bad, disk, module)

    def test_extra_file_and_symlink(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "extra"
            path.touch()
            with self.assertRaises(ValueError):
                diagnostic.verify(Path(tmp), RECORD)
            path.unlink()
            path.symlink_to("absent")
            with self.assertRaises(ValueError):
                diagnostic.verify(Path(tmp), RECORD)


class EvidenceTests(unittest.TestCase):
    def test_boundaries(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "ranges"
            sp.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "boot",
                    HERE / "ranges.c", "-o", binary], check=True)
            sp.run([binary], check=True)

    def test_linked_sgi_and_secondary(self):
        reset = [0xd51c1109, 0x92405de0]
        send = [0xd5033a9f, 0xd518cba8, 0xd5033fdf]
        diagnostic.check_instructions(reset, send)
        for sequence in (send[:1], send[1:], send[:2], send[::-1]):
            with self.assertRaises(ValueError):
                diagnostic.check_instructions(reset, sequence)
        with self.assertRaises(ValueError):
            diagnostic.check_instructions(reset[::-1], send)

    def test_result_all_fields(self):
        for p in PROFILES:
            n = len(p.cores)
            fields = ["EL0t", "PC=100004000"] + [f"X{i:02}={v:x}" for i, v in enumerate(
                [1, 1, n, 4096, n, p.gib << 10, (p.gib << 18) | n])]
            check_result(" ".join(fields), 0x100004000, n, p.gib)
            for k in range(len(fields)):
                with self.assertRaises(ValueError):
                    check_result(" ".join(fields[:k] + fields[k+1:]), 0x100004000, n, p.gib)

    def test_bad_cpu_evidence(self):
        data = {
            "_armcpu_smp_seen_mpidr": list(range(12)),
            "_armcpu_core_timer": [5] * 12, "_surface_m4_ticks": [3] * 12,
            "_armcpu_core_sgi": [9] * 12, "_surface_m4_sgi": [8] * 12,
            "_surface_m4_work": [1] * 12, "_surface_m4_ipi": [1] * 12,
            "_armcpu_smp_step": [7] * 12, "_armcpu_smp_fail": [0] * 12, "_armcpu_smp_psci_rc": [0] * 12,
        }
        symbols = {key: 64 * i for i, key in enumerate(data)}
        memory = {symbols[key] + 4 * i: v for key, values in data.items() for i, v in enumerate(values)}

        def read(key):
            return memory[symbols[key]]

        check_cpus(read, symbols, 12, bytearray())
        for key, bad in [("_armcpu_smp_seen_mpidr", 3), ("_armcpu_core_timer", 4),
                         ("_armcpu_core_sgi", 8), ("_surface_m4_work", 0), ("_surface_m4_ipi", 2),
                         ("_armcpu_smp_step", 3), ("_armcpu_smp_fail", 1), ("_armcpu_smp_psci_rc", -1)]:
            address = symbols[key] + 4 * 11
            old, memory[address] = memory[address], bad
            with self.assertRaises(ValueError):
                check_cpus(read, symbols, 12, bytearray())
            memory[address] = old
        self.assertNotIn("_m4_item", symbols)

    def test_blank_screen(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "screen.ppm"
            path.write_bytes(b"P6\n80 96\n255\n" + bytes(80 * 96 * 3))
            with self.assertRaises(ValueError):
                result_rows(path)


if __name__ == "__main__":
    unittest.main()
