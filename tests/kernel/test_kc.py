# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Offline regression tests. No VM binaries, Mac installation or keys required."""
import hashlib
from pathlib import Path
import re
import struct
import sys
import unittest
import tempfile
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "kernel"))
import kc
import checkpoint
from k27_full import virt_adt
from kc_guest import check_state, dyld_entry, last_text, round_trips
from pid1 import bundle, disk
from surface_adt import build_surface_adt
from verify_stage1 import parse_adt


class FileSetTests(unittest.TestCase):
    def test_local_diagnostic_menu(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "efi").mkdir()
            for name in ("efi/UniXNU.efi", "efi/DarwinBoot.efi", "License-corecrypto.txt", "kernel", "probe"):
                (root / name).write_bytes(name.encode())
            driver = "SURFACE-M2 before EBS\0-v cpus=1 sheng-smp=0 surface-m2=2\0".encode("utf-16-le")
            (root / "efi/DarwinBoot.efi").write_bytes(driver)
            for wrong in (b"", driver + b"N4KROOT", driver + b"M2-QEMU", driver + "rd=md0".encode("utf-16-le")):
                with self.assertRaises(ValueError):
                    checkpoint.check_loader(wrong)
            media = root / "test"
            with patch.multiple(checkpoint, BUILD=root, M1=root/"probe", KERNEL=root/"kernel",
                                check_surface_kernel=lambda *a, **kw: {}):
                with self.assertRaises(ValueError):
                    checkpoint.stage(media)
                self.assertFalse(media.exists())
                with patch.object(checkpoint, "PROBE", hashlib.sha256(b"probe").hexdigest()):
                    checkpoint.stage(media)
                    with self.assertRaises(FileExistsError):
                        checkpoint.stage(media)
            menu = media / "EFI/UniXNU"
            self.assertEqual((menu/"SurfaceProbe.efi").read_bytes(), b"probe")
            config = (menu/"unixnu.toml").read_bytes()
            self.assertIn(b'default = "m1"', config)
            self.assertEqual(config.count(b"[[entry]]"), 2)
            self.assertNotIn(b"rd=md0", config)
            checkpoint.check_surface_adt((menu/"checkpoint.macho.adt").read_bytes(), parse_adt)

    def test_placement(self):
        actual = {"__TEXT": 1, "__DATA": 2, "__KLDDATA": 3, "__TEXT_EXEC": 4}
        flags = " ".join(f"-Wl,-segaddr,{k},{v:#x}" for k, v in actual.items())
        self.assertTrue(kc.matches(actual, flags))
        self.assertFalse(kc.matches(actual, ""))
        actual["__DATA"] += 0x4000
        self.assertFalse(kc.matches(actual, flags))

    def test_extension_text(self):
        kc.check_code(b"abc", b"abc")
        for old, new in ((b"", b""), (b"abc", b"abd"), (b"abc", b"")):
            with self.assertRaises(ValueError):
                kc.check_code(old, new)

    def test_tree(self):
        data = build_surface_adt()
        chosen = parse_adt(data)["children"]["chosen"]
        ordinary = virt_adt(data, ramdisk=True)
        for trust in (True, False):
            tree = parse_adt(virt_adt(data, ramdisk=True, manifest=b"record", trust=trust))
            test = tree["children"]["chosen"]
            self.assertEqual(test["props"]["boot-manifest-hash"], hashlib.sha384(b"record").digest())
            self.assertEqual(set(test["props"]) - set(chosen["props"]), {
                "chip-id", "board-id", "security-domain", "unique-chip-id", "osenvironment",
                "crypto-hash-method", "boot-manifest-hash"})
            memory = test["children"]["memory-map"]["props"]
            self.assertEqual(memory["RAMDisk"], bytes(16))
            self.assertEqual(memory.get("TrustCache"), bytes(16) if trust else None)
        self.assertNotIn(b"TrustCache", data)
        self.assertNotIn(b"boot-manifest-hash", ordinary)
        for args in ((True, None, True), (False, b"x", True), (True, b"", False)):
            with self.assertRaises(ValueError):
                virt_adt(data, *args)

    def test_disk(self):
        init, dyld = b"I" * 4097, b"D" * 4100
        image = disk(init, dyld)
        self.assertEqual(struct.unpack_from("<8sII4Q", image), (b"N4KROOT\0", 1, 2, 4096, 4097, 12288, 4100))
        self.assertEqual(image[4096:8193], init)
        self.assertEqual(image[12288:16388], dyld)
        self.assertEqual(len(image), 20480)
        for inputs in ((b"", dyld), (init, dyld[:4099]), (init, bytes(32 << 20))):
            with self.assertRaises(ValueError):
                disk(*inputs)

    def test_unknown_cache(self):
        with self.assertRaises(ValueError):
            bundle(bytes(64), set())


class ObserverTests(unittest.TestCase):
    def setUp(self):
        self.state = dict(_surface_m2_stage=3, _real_ncpus=1, _page_size=4096, _crypto_init=1,
                          _prng_ready=1, _armcpu_gic_ready=1, _trust_cache_static_init=1,
                          _rootdevice=int.from_bytes(b"md0\0", "little"),
                          _num_static_trust_caches=1, _surface_m2_root_stage=4, _surface_m2_root_error=0,
                          _surface_m2_root_sample=42, _virt_mac_amfi_launch_permissive=0,
                          _debugger_panic_str=0, _initproc=1, _rootvnode=1, _armcpu_timer_interrupts=2,
                          _g_crypto_funcs=1, _cs_native4k_ready_blobs=2, _cs_native4k_page_checks=1,
                          _amfi=100, _libCoreEntitlements=199, _img4if=200, _coretrust=300, _pthread_functions=400)
        self.bounds = {kc.AMFI: (100, 200), "com.apple.security.AppleImage4": (200, 300),
                       "com.apple.kext.CoreTrust": (300, 400), "com.apple.kec.pthread": (400, 500)}

    def check(self, pid1=True):
        check_state(lambda key, width: self.state[key], self.bounds, 42, pid1)

    def test_pre_exec(self):
        self.check()
        with self.assertRaises(ValueError):
            self.check(False)
        self.state["_num_static_trust_caches"] = 0
        self.check(False)
        with self.assertRaises(ValueError):
            self.check()

    def test_misleading_indicators(self):
        for name, wrong in (("_amfi", 200), ("_libCoreEntitlements", 0), ("_img4if", 301),
                            ("_pthread_functions", 5), ("_coretrust", 100), ("_initproc", 0), ("_rootdevice", 0),
                            ("_armcpu_timer_interrupts", 0), ("_virt_mac_amfi_launch_permissive", 1),
                            ("_debugger_panic_str", 1), ("_surface_m2_root_sample", 41), ("_page_size", 16384),
                            ("_cs_native4k_ready_blobs", 1), ("_cs_native4k_page_checks", 0)):
            with self.subTest(name=name):
                original = self.state[name]
                self.state[name] = wrong
                with self.assertRaises(ValueError):
                    self.check()
                self.state[name] = original


class TraceTests(unittest.TestCase):
    def setUp(self):
        self.image = bytearray(4096)
        struct.pack_into("<6I", self.image, 0, 0xfeedfacf, 0x100000c, 2, 7, 2, 360)
        struct.pack_into("<II16s4Q", self.image, 32, 0x19, 72, b"__TEXT", 0, 4096, 0, 4096)
        struct.pack_into("<4I", self.image, 104, 5, 288, 6, 68)
        struct.pack_into("<Q", self.image, 104 + 272, 0x200)
        struct.pack_into("<II", self.image, 0x300, 0xd4001001, 0xd4001001)
        self.start = b"Exception return from AArch64 EL2 to AArch64 EL0 PC 0x1200\n"
        self.call = (b"Taking exception 2 [SVC] on CPU 0\n...from EL0 to EL2\n"
                     b"...with ESR 0x15/0x56000080\n...with SPSR 0x60000000\n...with ELR 0x1304\n"
                     b"...to EL2 PC 0xffff0000 PSTATE 0x89\n"
                     b"Exception return from AArch64 EL2 to AArch64 EL0 PC 0x1304\n")

    def test_round_trips(self):
        self.assertEqual(dyld_entry(self.image), (512, 4096))
        stream = self.start + self.call * 2 + self.call.replace(b"1304", b"1308")
        self.assertEqual(round_trips(stream, self.image), (3, 2))

    def test_false_positives(self):
        for trace in (self.call, self.start, self.start + self.call[:-12],
                      self.start + self.call.replace(b"ELR 0x1304", b"ELR 0x1308"),
                      self.start.replace(b"1200", b"1204") + self.call,
                      self.start + self.call.replace(b"1304", b"1320"),
                      self.start + self.call.replace(b"EL0 to", b"EL1 to"),
                      self.start + self.call.replace(b"60000000", b"60000008"),
                      self.start + self.call.replace(b"56000080", b"56000081")):
            self.assertEqual(round_trips(trace, self.image), (0, 0))

    def test_truncated_and_wrong_images(self):
        for pos, value in ((0, 0), (12, 2), (16, 3), (36, 0), (56, 1), (112, 7), (376, 0x2000)):
            invalid = self.image.copy()
            struct.pack_into("<I", invalid, pos, value)
            with self.assertRaises(ValueError):
                dyld_entry(invalid)
        with self.assertRaises(ValueError):
            dyld_entry(self.image[:20])



class ScreenText(unittest.TestCase):
    def test_the_end_of_the_ring(self):
        """What the kernel wrote last, from a ring that is not full, just full, and written over."""
        base, room = 0xfffffff00a000000, 64
        for text in (b"", b"short", b"x" * 64, bytes(range(65, 91)) * 4):
            ring = bytearray(room)
            for i, c in enumerate(text):
                ring[i % room] = c
            state = {"_x1e_klog_buf": base, "_x1e_klog_cap": room, "_x1e_klog_pos": len(text)}

            def monitor(command):
                count, at = re.fullmatch(r"x /(\d+)bx (0x[0-9a-f]+)", command).groups()
                at = int(at, 16) - base
                return " ".join(f"{v:#04x}" for v in ring[at:at + int(count)])
            for most in (8192, 50, 64):
                with self.subTest(text=text, most=most):
                    self.assertEqual(last_text(lambda name, size=4: state[name], monitor, most), text[-min(most, room):])


if __name__ == "__main__":
    unittest.main()
