# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Offline tests, with synthetic data only. No firmware, SDK or network."""
import contextlib
import io
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path[:0] = [str(Path(__file__).resolve().parents[2] / folder) for folder in ("installer", "userspace", "kernel")]
import media
import build
from qemu import check_result
from surface_tree import make_tree, check_tree
from surface_adt import GICD, GICR, GICR_STRIDE
from verify_stage1 import parse_adt


class DiskTests(unittest.TestCase):
    def setUp(self):
        self.init = b"pid1"
        self.probe = bytes(4092) + b"\x5a" * 4 + b"\xa5" * 4
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "init").write_bytes(self.init)
            (root / "probe").write_bytes(self.probe)
            with contextlib.redirect_stdout(io.StringIO()):
                build.build_n4kroot_ramdisk(root / "init", root / "probe", root / "img")
            self.disk = (root / "img").read_bytes()

    def test_vfs_sample(self):
        self.assertEqual(build.check_disk(self.disk, self.init, self.probe), 0xa5a5a5a55a5a5a5a)

    def test_invalid_disk(self):
        for i in (0, 8, 12, 16, 24, 32, 40, 48, 4096, 8192, 8192 + 4096, len(self.disk) - 1):
            disk = bytearray(self.disk)
            disk[i] ^= 1
            with self.subTest(i=i), self.assertRaises(ValueError):
                build.check_disk(disk, self.init, self.probe)

    def test_zero_sample(self):
        disk = self.disk[:8192] + bytes(8192)
        with self.assertRaisesRegex(ValueError, "boundary"):
            build.check_disk(disk, self.init, bytes(4100))

    def test_local_code_directories(self):
        first, second = b"a" * 20, b"b" * 20
        data = build.boot_module([second, first])
        self.assertEqual(len(data), 80)
        self.assertEqual(data, build.boot_module([first, second]))
        self.assertEqual(struct.unpack_from("<III", data), (1, 8, 2))
        self.assertEqual(struct.unpack_from("<I20sI20sI", data, 28), (2, first, 2, second, 2))
        for items in ([], [first], [first, first], [first, second, second], [first, second[:-1]]):
            with self.assertRaises(ValueError):
                build.boot_module(items)


class TreeTests(unittest.TestCase):
    def test_surface_hardware(self):
        data = make_tree(b"build")
        check_tree(data, b"build")
        root = parse_adt(data)["children"]
        bus = root["arm-io"]
        intc = bus["children"]["intc"]["props"]
        self.assertEqual(struct.unpack("<3Q", bus["props"]["ranges"])[1], GICD)
        self.assertEqual(struct.unpack("<4Q", intc["reg"])[2], GICR - GICD)
        self.assertEqual(int.from_bytes(intc["redistributor-stride"], "little"), GICR_STRIDE)
        chosen = root["chosen"]
        self.assertFalse({"chip-id", "board-id", "unique-chip-id"} & chosen["props"].keys())
        slots = chosen["children"]["memory-map"]["props"]
        self.assertEqual(slots.keys(), {"name", "RAMDisk", "TrustCache"})
        self.assertEqual(slots["RAMDisk"], bytes(16))
        self.assertEqual(slots["TrustCache"], bytes(16))

    def test_emulator_never_accepted_as_hardware(self):
        data = make_tree(b"build", emulated=True)
        check_tree(data, b"build", emulated=True)
        with self.assertRaises(ValueError):
            check_tree(data, b"build")

    def test_mismatched_manifest_and_stale_slot(self):
        data = make_tree(b"build")
        with self.assertRaises(ValueError):
            check_tree(data, b"other")
        for key in (b"RAMDisk", b"TrustCache"):
            dirty = bytearray(data)
            dirty[dirty.index(key + b"\0") + 36] = 1
            with self.assertRaises(ValueError):
                check_tree(dirty, b"build")


class MenuTests(unittest.TestCase):
    def test_default_and_order(self):
        self.assertTrue(media.CONFIG.startswith(media.checkpoint.CONFIG))
        self.assertEqual(media.CONFIG.count(b"[[entry]]"), 3)
        self.assertEqual(media.CONFIG.count(b"rd=md0"), 1)
        self.assertIn(b'default = "m1"', media.CONFIG)
        self.assertIn(b'timeout = 10\n', media.CONFIG)

    def test_driver_pair(self):
        disk, module = b"our disk", b"our module"
        markers = ("SURFACE-M3 before EBS\0SURFACE-M2 before EBS\0SURFACE-M3 read-only md0\0"
                   "-v cpus=1 sheng-smp=0 surface-m2=2\0-v cpus=1 sheng-smp=0 surface-m2=2 rd=md0\0")
        driver = markers.encode("utf-16-le") + disk + module
        media.check_loader(driver, disk, module)
        for wrong in (driver + b"M2-QEMU", driver + disk, driver[5:], driver[:-2], disk + module):
            with self.assertRaises(ValueError):
                media.check_loader(wrong, disk, module)

    def test_stage_never_overwrites(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root / "binary"
            source.write_bytes(b"binary")
            out = root / "output"
            with patch.multiple(media, WORK=root, OUTPUT=out, FILES={n: source for n in media.FILES}):
                media.stage(b"record")
                media.verify(out, b"record")
                with self.assertRaises(FileExistsError):
                    media.stage(b"record")
                extra = out / "extra"
                extra.write_bytes(b"unexpected")
                with self.assertRaises(ValueError):
                    media.verify(out, b"record")
                extra.unlink()
                image = out / media.MENU / "m3.img"
                image.write_bytes(b"wrong")
                (out / "SHA256SUMS").write_text(media.sums(out))
                with self.assertRaises(ValueError):
                    media.verify(out, b"record")
                image.unlink()
                image.symlink_to(source)
                with self.assertRaises(ValueError):
                    media.verify(out, b"record")


class ResultTests(unittest.TestCase):
    def setUp(self):
        self.regs = "EL0t PC=4000 X00=1 X01=1 X02=7 X03=7 X04=2a00 X05=7 X06=1 X07=1000"

    def test_pid_is_dynamic(self):
        check_result(self.regs, 0x4000, 7, 0x2a00)

    def test_kernel_crosscheck(self):
        for pid, status in ((7, 9), (7, 0x2900), (7, 0x2a09), (1, 0x2a00), (2, 0x2a00)):
            with self.subTest(pid=pid, status=status), self.assertRaises(ValueError):
                check_result(self.regs, 0x4000, pid, status)

    def test_every_register_and_stop_point(self):
        for field in self.regs.split():
            with self.subTest(field=field), self.assertRaises(ValueError):
                check_result(self.regs.replace(field, "EL2t" if field == "EL0t" else field[:3] + "=0"), 0x4000, 7, 0x2a00)
