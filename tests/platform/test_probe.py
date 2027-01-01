# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "diagnostics"))
import probe
import report


def record(phase=1, **values):
    words = [0]*128
    for name, value in dict(magic=probe.MAGIC, session=377, phase=phase, sequence=1,
                            mmio_checked=1, ste_read=1, ste0=13, result=13, **values).items():
        words[probe.FIELDS.index(name)] = value
    data = struct.pack("<127Q", *words[:127])
    return data + struct.pack("<Q", zlib.crc32(data))


class Probe(unittest.TestCase):
    def test_model(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp)/"probe"
            subprocess.run(["clang", "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            HERE/"probe.c", "-o", exe], check=True)
            subprocess.run([exe], check=True, timeout=10)

    def test_disk_and_mirror(self):
        self.assertEqual(len(probe.FIELDS), 127)
        e = record(root=0x87000000, root_pages=2, root_kind=0, root_last_kind=0, idr0=32768)
        key = probe.decode(e, 1)["crc"]
        k = record(2, efi_crc=key, root=0x87000000, final_root_span=8192, final_root_kind=4)
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            log = base/"private/var/log"
            log.mkdir(parents=True)
            (base/"SURFLOG").mkdir()
            fat = base/"SURFLOG/M66.BIN"
            fat.write_bytes(probe.HEADER+e+bytes(15*1024))
            (log/"surface-m66-00.bin").write_bytes(e+k)
            boot, = probe.collect(base, base)["boots"]
            self.assertTrue(boot["mirror"] and boot["fat_match"] and boot["efi"]["atos"])
            self.assertTrue(boot["delta"]["root_type_changed"])
            self.assertEqual(boot["delta"]["changed"], ["idr0"])
            self.assertNotIn("local_words",boot["efi"])
            fat.write_bytes(probe.HEADER+e[:-1]+b"a"+bytes(15*1024))
            summary = probe.collect(base, base)
            self.assertEqual(summary["damaged_slots"], [0])
            self.assertFalse(summary["boots"][0]["fat_match"])
            self.assertTrue(summary["boots"][0]["mirror"])
            (log/"surface-m66-01.bin").symlink_to(log/"surface-m66-00.bin")
            self.assertEqual(len(probe.collect(data=base)["rejected"]), 1)
            (log/"surface-m66-02.bin").write_bytes(record()+k)
            self.assertEqual(len(probe.collect(data=base)["rejected"]), 2)
            with self.assertRaises(ValueError):
                probe.slots(bytes(17*1024))

    def test_no_cross_boot(self):
        k = record(2, efi_crc=51, file_result=3)
        self.assertEqual(probe.read_pair(bytes(1024)+k, {})[0], None)
        with self.assertRaises(ValueError):
            probe.read_pair(record()+k, {})
        self.assertEqual(probe.slots(probe.EMPTY), ([], []))
        self.assertEqual(probe.slots(probe.HEADER+bytes(1024)+record()+bytes(14*1024)), ([], [1]))
        row = ("Surface M61 capture token=ffff0102 efi=13 fat=0 fatus=100 mirror=1 kernel=13 "
               "usec=125 saved=0 writeus=130 atos=1")
        self.assertIsNotNone(report.decode(row))
        self.assertIsNone(report.decode(row.replace("atos=1","atos=3")))
        self.assertIsNone(report.decode(row.replace("fat=0","fat=10")))

    def test_ebs_attempts(self):
        k=probe.decode(record(2, edges=0x9d024202, cursors=150<<27, iort_policy=1,
                              exit_info=(81<<32)|15, final_attempt=2, revision=19),2)
        summary=probe.describe(k)
        self.assertEqual(summary["exit_sampling_us"],81)
        rows=summary["exit_samples"]
        self.assertEqual([r["point"] for r in rows],["before","retry","before","success"])
        self.assertEqual([r["stream"] for r in rows],["no-leaf"]*3+["stage-2-only"])
        self.assertEqual(rows[-1]["producer"],150)
        self.assertEqual(summary["route_policy"],"unique")

    def test_missing_leaf_and_unreadable_parent_are_distinct(self):
        e = probe.decode(record(strcfg=0x10213, device=1, link=0x23), 1)
        k = probe.decode(record(2, strcfg=0x10213, device=1, link=0xf023,
                                parent=0x90000009, producer=1, consumer=1), 2)
        e.update(ste_read=0, ste0=0, result=8, stable=1)
        self.assertEqual(probe.describe(e)["parent_span"], 0)
        self.assertIsNone(probe.describe(e)["identity_bytes"])
        self.assertEqual(probe.describe(k)["parent_span"], 9)
        delta = probe.compare(e, k)
        self.assertFalse(delta["link_speed_or_width_changed"])
        self.assertCountEqual(delta["changed"], ["producer", "consumer", "parent"])
        self.assertNotIn("ste0", delta["compared"])
        e.update(result=7, link=0x13)
        self.assertIsNone(probe.describe(e)["parent_span"])
        self.assertNotIn("parent", probe.compare(e, k)["compared"])
        self.assertTrue(probe.compare(e, k)["link_speed_or_width_changed"])
