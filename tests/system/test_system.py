# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
import copy
import hashlib
import io
import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
from types import SimpleNamespace
from uuid import UUID, uuid4
import zlib
sys.path[:0] = [str(Path(__file__).resolve().parents[2] / folder) for folder in ("installer", "kernel", "userspace", "platform/smp")]
import system_image as image
import virt_apfs
from run_apfs import confirmed_group, confirmed_services, aes_status, aes_compat_status, run
from run_qemu import command
import data_clone
import collection
import desktop
from desktop import boot_args


def tlv(tag, payload):
    n=len(payload)
    size=bytes([n]) if n<128 else (bytes([129,n]) if n<256 else bytes([130])+n.to_bytes(2,"big"))
    return bytes([tag])+size+payload


def fixture():
    value=bytes(range(32))
    auth=value+bytes(176)
    payload=tlv(48,tlv(22,b"IM4P")+tlv(22,b"isys")+tlv(22,b"1")+tlv(4,auth))
    manifest=tlv(48,tlv(22,b"IM4M")+tlv(4,hashlib.sha384(payload).digest()))
    blob=tlv(48,tlv(22,b"IMG4")+payload+tlv(160,manifest))
    report=dict(snapshot="com.apple.os.update-"+value.hex().upper(),manifest=hashlib.sha384(manifest).hexdigest(),
                auth=hashlib.sha256(blob).hexdigest(),boot=str(uuid4()),root=str(uuid4()))
    return report,blob,auth,manifest


def gpt(sector):
    disk=bytearray(512*sector)
    entries=bytearray(128*128)
    identifier=uuid4()
    for i,(kind,first) in enumerate([(image.ISC,64),(image.APFS,192)]):
        struct.pack_into("<16s16sQQ",entries,128*i,kind.bytes_le,uuid4().bytes_le,first,first+95)
        struct.pack_into("<4sIQ",disk,sector*first+32,b"NXSB",4096,10)
        disk[sector*first+72:sector*first+88]=uuid4().bytes
    for pos,other,t in ((1,511,2),(511,1,511-len(entries)//sector)):
        h=bytearray(struct.pack("<8sIIII4Q16sQIII",b"EFI PART",65536,92,0,0,pos,other,
            48,460,identifier.bytes_le,t,128,128,zlib.crc32(entries)))
        struct.pack_into("<I",h,16,zlib.crc32(h))
        disk[pos*sector:pos*sector+92]=h
        disk[t*sector:t*sector+len(entries)]=entries
    return disk


class PagesInTheEmulator(unittest.TestCase):
    def test_what_pages_sh_says(self):
        """tests/system/run_internal.py off WORK pages: a test that is wrong, missing or not finished is noticed, and so are pages of another size."""
        import run_internal
        said = "hw.pagesize: 16384\n17179869184\n17131503616\n" + "== 10:00:00 a test\nPASS 5 rounds\nended 0\n" * 4 + "== 10:00:09 end\n"
        run_internal.pages(said, 16384)
        for old, new in (("PASS 5", "WRONG 5"), ("PASS 5", "FAIL 5"), ("PASS 5", ""), ("ended 0", "ended 137"), (" end\n", "\n"), ("16384", "4096"), ("17131503616", "13956546560")):
            with self.subTest(old=old, new=new), self.assertRaises(AssertionError):
                run_internal.pages(said.replace(old, new, 1), 16384)

    def test_what_fill_says(self):
        """off WORK compress: it counts only if pages were compressed while the memory was filled, and restored while it was read."""
        import run_internal
        said = "hw.pagesize: 16384\nfill 16 GB\ncompressed 300000 restored 20 pages since\nread 16 GB\ncompressed 400000 restored 300000 pages since\nended 0\n"
        run_internal.compressed(said, 16384)
        for old, new in (("16384", "4096"), ("ended 0", "ended 137"), ("read 16 GB", "WRONG at 3 GB"), ("compressed 300000", "compressed 0"), ("restored 300000", "restored 20"),
                         ("compressed 400000 restored 300000 pages since\n", "")):
            with self.subTest(old=old, new=new), self.assertRaises(AssertionError):
                run_internal.compressed(said.replace(old, new, 1), 16384)


class InputsOfTheCollection(unittest.TestCase):
    def test_includes_are_followed(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name, text in {"drivers/a/Main.cpp": '#include <IOKit/IOLib.h>\n#include "Near.h"\n  #  include "../../platform/Far.h"\n#include "made_by_the_build.h"\n// #include "Comment.h"\n',
                               "drivers/a/Near.h": '#pragma once\n#include "Main.h"\n#include "../../tests/Model.h"\n', "drivers/a/Main.h": '#include "Near.h"\n', "drivers/a/Comment.h": "",
                               "platform/Far.h": '#include "deep/Deeper.inc"\n#include "../../outside.h"\n', "platform/deep/Deeper.inc": "", "tests/Model.h": '#include "More.h"\n', "tests/More.h": ""}.items():
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                (root / name).write_text(text)
            near = ["drivers/a/Main.h", "drivers/a/Near.h", "platform/Far.h", "platform/deep/Deeper.inc"]
            self.assertEqual(collection.included(["drivers/a/Main.cpp"], root, leave=("tests/",)), near)
            self.assertEqual(collection.included(["drivers/a/Main.cpp"], root), sorted(near + ["tests/Model.h", "tests/More.h"]))
            self.assertEqual(collection.included(["drivers/a/Main.cpp", *near[:2], "not/there.cpp"], root, leave=("tests/",)), near[2:])

    def test_every_driver(self):
        """What a driver of the Surface includes is among the inputs, so that a change in it makes an old collection known as old."""
        sources = [*collection.TABLET.values(), "drivers/display/SurfaceDisplay.cpp", "drivers/usb/SurfaceHost.cpp", "drivers/gpu/SurfaceGPU.cpp"]
        headers = collection.included(sources, leave=("tests/",))
        for name in ("platform/handoff/ExactWindow.h", "platform/TableNeighbours.h", "drivers/gpu/FarMemory.h", "drivers/cpu/HeatNote.h"):
            self.assertIn(name, headers)
        with patch.object(collection, "gpu_firmware", return_value={}), patch.object(collection, "NET_PIN", "pin", create=True), patch.object(collection, "ATH_PIN", "pin", create=True), \
                patch.object(collection.kc, "digest", side_effect=lambda path: str(path)):
            listed = collection.inputs(3, display=True, desktop=True, sam=True)
        missing = [name for name in collection.included([n for n in listed if (collection.ROOT / n).is_file()], leave=("tests/",)) if name not in listed]
        self.assertEqual(missing, [])


class SystemImage(unittest.TestCase):
    def test_urs1_uses_device_factory_without_controller_register_override(self):
        header = "virtual void opaque299_340410();\nvirtual void opaque420_269576();"
        slots = [(0, 0, "")] * 427
        slots[299] = (0, 0, "__ZN22AppleUSBHostController21createIOUSBHostDeviceE31tInternalUSBHostConnectionSpeedtj")
        slots[420] = (0, 0, "__ZN12AppleUSBXHCI10regWrite32Eyjj")
        adapted = collection.input_device_slot(header, slots)
        self.assertIn("IOUSBHostDevice *opaque299_226219", adapted)
        self.assertNotIn("regWrite32", adapted)
        self.assertIn("opaque420_269576", adapted)
        wrong = slots.copy()
        wrong[299] = (0, 0, "unexpected")
        with self.assertRaises(ValueError):
            collection.input_device_slot(header, wrong)
        for wrong in (header + header, header.splitlines()[1]):
            with self.assertRaises(ValueError):
                collection.input_device_slot(wrong, slots)

    def test_desktop_urs1_is_an_explicit_second_host(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(collection, "compile_object"):
            def match(port, gui, second):
                spec = collection.compile_bridge(Path(tmp), port, desktop=gui, desktop_input=second)
                manifest = json.loads(spec.read_text())
                hub = [v for v in manifest["vtable"] if v["class"] == "SurfaceHubDevice"]
                self.assertEqual(bool(hub), port == 3 and (not gui or second))
                if hub:
                    self.assertEqual(hub[0]["base"], "IOUSBHostDevice")
                    self.assertEqual(hub[0]["slots"], 420)
                return manifest["personalities"]

            one = match(3, True, False)
            self.assertNotIn("SurfaceInputHost", one)
            self.assertNotIn("SurfaceInputHost", match(2, True, False))
            dual = match(3, True, True)
            secondary = dual.pop("SurfaceInputHost")
            self.assertEqual(one, dual)
            self.assertEqual(secondary["IOResourceMatch"], "SurfaceM5URS0")
            self.assertEqual(secondary["SurfaceUSBPort"], 1)
            self.assertIs(secondary["SurfaceDesktopInput"], True)
            self.assertNotEqual(secondary["IOMatchCategory"], one["SurfaceHost"]["IOMatchCategory"])
            self.assertNotIn("SurfaceDesktopInput", match(3, False, False)["SurfaceInputHost"])
            for port, gui in ((2, True), (0, False), (1, False), (3, False)):
                with self.assertRaises(ValueError):
                    match(port, gui, True)

    def test_desktop_urs1_rejects_mixed_or_missing_drivers(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(collection.kc, "digest", return_value="test"), \
                patch.object(collection, "inputs", return_value={}):
            base = Path(tmp)
            components = [collection.BUNDLE, collection.DISPLAY, collection.AES_COMPAT, collection.AES_EAN,
                          collection.CPU_METAL, collection.ETHERNET]
            drivers = ["com.apple.driver.usb.AppleUSBHub", "com.apple.driver.usb.IOUSBHostHIDDevice",
                       "com.apple.driver.usb.AppleUSBHostCompositeDevice", "com.apple.iokit.IOHIDFamily"]
            rec = dict(source=collection.DESKTOP_PIN, kernel="test", port=3, fileset="test", inputs={},
                       members=components + drivers, urs1=True)
            path = base / "record.json"
            path.write_text(json.dumps(rec))
            self.assertEqual(desktop.evidence(base, 3, urs1=True), path.read_bytes())
            with self.assertRaises(ValueError):
                desktop.evidence(base, 3)
            with self.assertRaises(ValueError):
                desktop.evidence(base, 2, urs1=True)
            for member in drivers:
                path.write_text(json.dumps(dict(rec, members=[x for x in rec["members"] if x != member])))
                with self.assertRaises(ValueError):
                    desktop.evidence(base, 3, urs1=True)
            rec.pop("urs1")
            path.write_text(json.dumps(rec))
            with self.assertRaises(ValueError):
                desktop.evidence(base, 3, urs1=True)

    def test_desktop_qemu_host_lock_timeouts(self):
        layout = {role: {"partition": str(uuid4())} for role in ("isc", "system")}
        virt = boot_args(layout, 2).split()
        surface = boot_args(layout, 3).split()
        for arg in ("ml-timeout-lock-scale=40", "ml-timeout-lock-panic-scale=40", "ml-timeout-ticket-lock-scale=40", "ml-timeout-debug-ack-scale=100"):
            self.assertIn(arg, virt)
        self.assertFalse([arg for arg in surface if "timeout" in arg])
        with patch.dict(os.environ, {"SURFACE_STAY": "1"}):
            self.assertIn("surface-stay=1", boot_args(layout, 2).split())
            self.assertFalse([arg for arg in boot_args(layout, 3).split() if arg.startswith("surface-stay")])
        self.assertFalse([arg for arg in virt + surface if arg.startswith("surface-stay")])
        self.assertLess(len(boot_args(layout, 2)) + 352, 1024)
        self.assertIn("surface-m5-root-media=" + layout["system"]["partition"], virt)
        self.assertIn("surface-m5-isc-media=" + layout["isc"]["partition"], virt)
        self.assertNotIn("rd=md0", virt)
        # A panic on the Surface can be told from a loss of power.
        self.assertIn("x1e-panic-wait=10", surface)
        self.assertNotIn("x1e-panic-wait=10", virt)
        # The loader adds what it has found out (boot/patches/surface-sam/0001), and nothing at all where 352 bytes no longer fit.
        self.assertLess(len(boot_args(layout, 3, sam=True)) + 352, 1024)

    def test_pages_of_16_KB_only_by_wish(self):
        """Nothing is different without the wish, and for the Surface it takes a second word (0038-pages-of-16-KB.md)."""
        layout = {role: {"partition": str(uuid4())} for role in ("isc", "system")}
        with patch.dict(os.environ):
            os.environ.pop("SURFACE_PAGES", None)
            os.environ.pop("SURFACE_PAGES_TRIAL", None)
            plain = boot_args(layout, 2), boot_args(layout, 3, sam=True)
            self.assertNotIn("surface-pages", " ".join(plain))
            os.environ["SURFACE_PAGES"] = "4"
            self.assertEqual(plain, (boot_args(layout, 2), boot_args(layout, 3, sam=True)))
            os.environ["SURFACE_PAGES"] = "16"
            self.assertEqual(sorted(boot_args(layout, 2).split()), sorted(plain[0].split() + ["surface-pages=16"]))
            with self.assertRaises(ValueError):
                boot_args(layout, 3, sam=True)
            os.environ["SURFACE_PAGES_TRIAL"] = "1"
            self.assertEqual(sorted(boot_args(layout, 3, sam=True).split()), sorted(plain[1].split() + ["surface-pages=16"]))
            self.assertLess(len(boot_args(layout, 3, sam=True)) + 352, 1024)
            os.environ["SURFACE_PAGES"] = ""
            self.assertEqual(plain[1], boot_args(layout, 3, sam=True))
            os.environ["SURFACE_PAGES"] = "64"
            with self.assertRaises(ValueError):
                boot_args(layout, 2)

    def test_internal_disk_arguments_and_menu(self):
        """27.3-0.1.6: the same arguments with the containers of the other disk, and the word that the system comes from there."""
        layout = {"system": {"partition": "11111111-2222-3333-4444-555555555555"}, "isc": {"partition": "66666666-7777-8888-9999-AAAAAAAAAAAA"}}
        own = dict(root="0A000000-0000-4000-8000-000000000001", boot="0A000000-0000-4000-8000-000000000002",
                   system="0A000000-0000-4000-8000-000000000003", isc="0A000000-0000-4000-8000-000000000004")
        args = boot_args(layout, 3, sam=True)
        other = desktop.own_args(args, layout, own)
        self.assertEqual(sorted(set(other.split()) ^ set(args.split())), sorted(
            [desktop.OWN_ARG, "surface-m5-root-media=" + own["system"], "surface-m5-isc-media=" + own["isc"],
             "surface-m5-root-media=" + layout["system"]["partition"], "surface-m5-isc-media=" + layout["isc"]["partition"]]))
        self.assertLess(len(other) + 352, 1024)
        with self.assertRaises(ValueError):
            desktop.own_args(other, layout, own)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "ids.json"
            path.write_text(json.dumps(own))
            self.assertEqual(desktop.own_ids(path), own)
            path.write_text(json.dumps(dict(own, boot=own["root"])))
            with self.assertRaises(ValueError):
                desktop.own_ids(path)
        text = desktop.entry("own", "macOS", "/EFI/BOOT/BOOTAA64.EFI", "own").decode()
        patch_ = (collection.ROOT / "boot/patches/unixnu-find-volume.patch").read_text()
        self.assertIn('find = "own"', text)
        self.assertTrue(all(f'(Which, "{word}")' in patch_ for word in ("own", "other")))

    def test_ep0_trace_is_an_explicit_dual_desktop_option(self):
        layout = {role: {"partition": str(uuid4())} for role in ("isc", "system")}
        default = boot_args(layout, 3)
        self.assertNotIn("IOUSBHostFamily-debug", default)
        traced = boot_args(layout, 3, usb_trace=True)
        self.assertEqual(traced, default + " IOUSBHostFamily-debug=0x4")
        with self.assertRaises(ValueError):
            boot_args(layout, 2, usb_trace=True)
        with self.assertRaisesRegex(ValueError, "dual-controller"):
            desktop.stage(None, None, 3, None, None, traced)

    def test_services_require_ready_and_finished(self):
        acm = b"AppleCredentialManager: start: started KE[1] (ready=YES) -> true."
        amfi = b"AMFI: finished: 1 1"
        self.assertTrue(confirmed_services(amfi + b"\n" + acm))
        for line in (amfi, acm, acm + amfi + b"2", acm.replace(b"YES", b"NO") + amfi,
                     acm + amfi[:-1] + b"0", acm.replace(b"true", b"false") + amfi):
            self.assertFalse(confirmed_services(line))

    def test_probe_is_separate(self):
        self.assertNotEqual(virt_apfs.BASE, virt_apfs.PROBE)
        self.assertNotIn(virt_apfs.WORK / "virt", [virt_apfs.BASE, virt_apfs.PROBE])
        self.assertNotIn(b"AES probe", virt_apfs.config())
        self.assertIn(b"AES probe", virt_apfs.config(True))
        self.assertNotIn(b"rd=md0", virt_apfs.config(True))
        self.assertIn("drivers/crypto/SurfaceVirtualAES.cpp", collection.inputs(2, True))
        for port in range(4):
            self.assertNotIn("drivers/crypto/SurfaceVirtualAES.cpp", collection.inputs(port))
            if port != 2:
                with self.assertRaises(ValueError):
                    collection.inputs(port, True)

    def test_compat_is_separate(self):
        self.assertEqual(len({virt_apfs.BASE, virt_apfs.PROBE, virt_apfs.COMPAT, virt_apfs.DATA}), 4)
        self.assertEqual(virt_apfs.variant(compat=True), (virt_apfs.COMPAT, virt_apfs.COMPAT, virt_apfs.ARGS))
        self.assertNotEqual(virt_apfs.variant(data_clone=True)[2], virt_apfs.variant(compat=True)[2])
        menu = virt_apfs.config(compat=True)
        self.assertIn(b"AES compat", menu)
        self.assertIn(b"synthetic", menu)
        self.assertNotIn(b"initrd", menu)
        self.assertNotIn(b"rd=md0", menu)
        for fn in (virt_apfs.config, virt_apfs.variant):
            for opts in (dict(probe=True, compat=True), dict(data_clone=True, compat=True),
                         dict(probe=True, data_clone=True, compat=True)):
                with self.assertRaises(ValueError):
                    fn(**opts)
        with self.assertRaises(ValueError):
            collection.inputs(2, True, True)
        with self.assertRaises(ValueError):
            collection.link(None, None, 2, aes_probe=True, aes_compat=True)
        files = {"drivers/crypto/" + name for name in
                 ("X1ESoftwareAES.cpp", "IOAESAcceleratorABI.h", "X1EBlockModes.hpp")}
        hashes = collection.inputs(2, aes_compat=True)
        self.assertTrue(files.issubset(hashes))
        self.assertNotIn("drivers/crypto/SurfaceVirtualAES.cpp", hashes)
        for name in files:
            self.assertEqual(hashes[name], collection.kc.digest(collection.ROOT / name))
        for port in range(4):
            self.assertNotIn("drivers/crypto/X1ESoftwareAES.cpp", collection.inputs(port))
            if port != 2:
                with self.assertRaises(ValueError):
                    collection.inputs(port, aes_compat=True)
                with self.assertRaises(ValueError):
                    collection.link(None, None, port, aes_compat=True)

    def test_compat_native_spec(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(collection, "compile_object") as compile_obj:
            for compat, name, bundle, prefix in (
                (False, "SurfaceVirtualAES", collection.AES, "_surface_aes"),
                (True, "X1ESoftwareAES", collection.AES_COMPAT, "_x1e_native_aes")
            ):
                spec = json.loads(collection.compile_aes(Path(tmp) / name, compat=compat).read_text())
                self.assertEqual(spec["bundle"], bundle)
                self.assertEqual(spec["start"], prefix + "_start")
                self.assertEqual(spec["stop"], prefix + "_stop")
                self.assertEqual(set(spec["personalities"]), {name})
                self.assertEqual(spec["personalities"][name]["IOClass"], name)
                self.assertEqual(spec["personalities"][name]["IOResourceMatch"], "IOBSD")
                self.assertEqual(spec["vtable"]["slots"], 285)
                self.assertEqual(spec["vtable"]["base"], "IOAESAccelerator")
                if compat:
                    self.assertEqual(compile_obj.call_args.kwargs["source"],
                                     collection.ROOT / "drivers/crypto/X1ESoftwareAES.cpp")

    def test_compat_uses_m5_compile_recipe(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            recipe = work / "kernel-el2/obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json"
            recipe.parent.mkdir(parents=True)
            recipe.write_text(json.dumps({"directory": str(work), "file": "original.cpp",
                                         "arguments": ["clang++", "-target", "arm64-apple-darwin",
                                                       "-c", "original.cpp", "-o", "original.o"]}))
            out = work / "aes"
            out.mkdir()
            with patch.object(collection,"KERNEL",work / "kernel.macho"), \
                    patch.object(collection.sp,"run") as compile_cmd:
                collection.compile_object(out, 2, "X1ESoftwareAES", source=collection.AES_SOURCE)
                cmd = compile_cmd.call_args.args[0]
                self.assertIn(str(collection.AES_SOURCE), cmd)
                self.assertIn("arm64-apple-darwin", cmd)
                self.assertIn("-DM5_PORT=2", cmd)
                self.assertNotIn("original.cpp", cmd)
                self.assertNotIn("original.o", cmd)
                self.assertEqual(json.loads((out / "objects.json").read_text()),
                                 [str(out / "X1ESoftwareAES.o")])
                compile_cmd.reset_mock()
                with self.assertRaises(ValueError):
                    collection.compile_object(out, 3, "X1ESoftwareAES", source=collection.AES_SOURCE)
                compile_cmd.assert_not_called()

    def test_compat_rejects_stale_or_mixed_record(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            (base / "m5.kc").write_bytes(b"test")
            normal = collection.ROOTS + collection.VM_SERVICES + [collection.BUNDLE]
            expected = collection.inputs(2, aes_compat=True)
            record = dict(source=collection.kc.PIN, kernel="test", port=2,
                          fileset="test", members=normal + [collection.AES_COMPAT],
                          inputs=expected)
            wrong = [
                dict(record, inputs=collection.inputs(2, aes_probe=True)),
                dict(record, inputs=dict(expected, **{"drivers/crypto/X1EBlockModes.hpp": "stale"})),
                dict(record, members=normal + [collection.AES, collection.AES_COMPAT]),
                dict(record, members=normal + [collection.AES_COMPAT, collection.AES_EAN]),
                dict(record, port=3),
            ]
            with patch.object(virt_apfs, "COMPAT", base), \
                    patch.object(collection.kc, "digest", return_value="test"), \
                    patch.object(virt_apfs, "inputs", return_value=expected), \
                    patch.object(virt_apfs.system, "inspect") as inspect:
                for obj in wrong:
                    (base / "record.json").write_text(json.dumps(obj))
                    with self.assertRaisesRegex(ValueError, "unmatched virtual KC"):
                        virt_apfs.evidence(base / "disk", base, compat=True)
                inspect.assert_not_called()

    def test_compat_members(self):
        normal = set(collection.ROOTS + collection.VM_SERVICES + [collection.BUNDLE])
        compat = normal | {collection.AES_COMPAT}
        probe = normal | {collection.AES}
        self.assertTrue(virt_apfs.check_members(compat, False, True))
        for wrong in (normal, probe, compat | {collection.AES}, compat | {"com.x1e.driver.EAN"}):
            self.assertFalse(virt_apfs.check_members(wrong, False, True))
        self.assertFalse(virt_apfs.check_members(compat, False))
        self.assertFalse(virt_apfs.check_members(compat, True))

    def test_compat_registration_not_crypto_success(self):
        marker = b"[x1e-aes] X1ESoftwareAES registered (AES-CBC + selector 2212)"
        self.assertEqual(aes_compat_status(b""), "unconfirmed")
        self.assertEqual(aes_compat_status(marker), "registered-synthetic")
        self.assertEqual(aes_compat_status(marker + b"\nFailed to derive xART key"), "xart-failed")
        self.assertEqual(aes_compat_status(marker + b"\nAppleImage4: encryption failed"), "image4-failed")
        self.assertEqual(aes_compat_status(b"[x1e-aes] corecrypto CBC callbacks not ready"), "unconfirmed")

    def test_compat_offline_read_only(self):
        cfg = SimpleNamespace(aes_probe=False, data_clone=False, aes_compat=True, clone=True)
        with self.assertRaisesRegex(ValueError, "read-only"):
            run(cfg)
        boot = Path("/test/esp")
        disk = Path("/test/disk.img")
        cfg = SimpleNamespace(qemu="qemu-system-aarch64", firmware=Path("/test/edk2.fd"))
        cmd = command(cfg, boot, disk, Path("/test/qmp"), "apfs")
        self.assertEqual(cmd[cmd.index("-nic") + 1], "none")
        self.assertIn(f"if=none,id=data,format=raw,readonly=on,file={disk}", cmd)

    def test_ram_rejects_compat(self):
        pkg = virt_apfs.pkg
        with tempfile.TemporaryDirectory() as tmp, patch.object(pkg.kc, "digest", return_value="test"), \
                patch.object(pkg.kc, "check_surface_kernel") as check:
            base = Path(tmp)
            for port in range(4):
                record = dict(source=pkg.kc.PIN, kernel="test", port=port, fileset="test",
                              members=collection.ROOTS + [collection.BUNDLE, collection.AES_COMPAT],
                              inputs=pkg.bridge_inputs(port))
                (base / "record.json").write_text(json.dumps(record))
                with self.assertRaises(ValueError):
                    pkg.inputs(base, port)
            check.assert_not_called()

    def test_virtual_platform_members(self):
        ram = set(collection.ROOTS + [collection.BUNDLE])
        normal = ram.union(collection.VM_SERVICES)
        aes = normal.union([collection.AES])
        self.assertTrue(virt_apfs.check_members(normal, False))
        self.assertTrue(virt_apfs.check_members(aes, True))
        self.assertFalse(virt_apfs.check_members(normal, True))
        self.assertFalse(virt_apfs.check_members(aes, False))
        self.assertFalse(virt_apfs.check_members(ram, False))
        for service in collection.VM_SERVICES:
            self.assertFalse(virt_apfs.check_members(normal - {service}, False))

    def test_probe_failure_is_not_success(self):
        kat = b"Surface M5 AES-CBC 128/192/256 self-test passed"
        reject = b"Surface M5 AES hardware-key request unsupported"
        self.assertEqual(aes_status(b""), "unconfirmed")
        self.assertEqual(aes_status(reject), "unconfirmed")
        self.assertEqual(aes_status(kat), "self-tested")
        self.assertEqual(aes_status(kat + b"\n" + reject), "hardware-key-unsupported")

    def test_observed_group(self):
        log = (b"BSD root: disk3s1, major 1\ndisk3s1 Rooting from snapshot\ndisk3s1 ROSV: apfs mounted RO\n"
               b"disk3s1 successfully validated on-disk root hash\nSurface M5 APFS read-only root stage=2\n"
               b"Surface M5 APFS /System/Volumes/Preboot read-only error=0\n"
               b"Surface M5 APFS /System/Volumes/Data read-only error=0\n"
               b"Surface M5 APFS volume roles=3\n[1(launchd)]")
        self.assertTrue(confirmed_group(b"disk3s1", 2, 3, log))
        concurrent = log.replace(b", major", b"identified disk3s4 (unit) as removable, major")
        self.assertTrue(confirmed_group(b"disk3s1", 2, 3, concurrent))
        for marker in log.splitlines():
            with self.subTest(missing=marker):
                self.assertFalse(confirmed_group(b"disk3s1", 2, 3, log.replace(marker, b"")))
        for stage, roles in ((0, 3), (1, 3), (2, 0), (2, 1), (2, 2)):
            self.assertFalse(confirmed_group(b"disk3s1", stage, roles, log))
        for device in (b"md0", b"disk", b"disk3s10", b"disk3s2"):
            self.assertFalse(confirmed_group(device, 2, 3, log))
        for bad in (log.replace(b"disk3s1", b"disk3s10", 1), log + b"M4 incomplete startup",
                    log.replace(b"disk3s1 successfully", b"disk3s2 successfully"),
                    log.replace(b", major", b"unknown, major")):
            self.assertFalse(confirmed_group(b"disk3s1", 2, 3, bad))

        rw = log.replace(b"/Data read-only", b"/Data clone-rw")
        passed = rw + b"\nSurface M5 APFS clone I/O stage=4 error=0\n"
        self.assertTrue(confirmed_group(b"disk3s1", 2, 3, passed, True, 4))
        for fail in (log, rw, passed.replace(b"stage=4", b"stage=2"),
                     passed.replace(b"error=0", b"error=30"), passed + log):
            self.assertFalse(confirmed_group(b"disk3s1", 2, 3, fail, True, 4))
        for stage in range(4):
            self.assertFalse(confirmed_group(b"disk3s1", 2, 3, passed, True, stage))
        self.assertFalse(confirmed_group(b"disk3s1", 2, 3, passed))
        self.assertFalse(confirmed_group(b"disk3s1", 2, 3, log, False, 4))

    def test_clone_profile(self):
        efi, kernel, args = virt_apfs.variant(data_clone=True)
        self.assertNotEqual(efi, kernel)
        self.assertEqual(kernel, virt_apfs.BASE)
        self.assertIn("surface-m5=6", args.split())
        self.assertNotIn("surface-m5=5", args.split())
        menu = virt_apfs.config(data_clone=True)
        self.assertEqual(menu.count(b"[[entry]]"), 1)
        self.assertIn(args.encode(), menu)
        self.assertIn(b"disposable Data clone", menu)
        self.assertNotIn(b"surface-m5=6", virt_apfs.config())
        with self.assertRaises(ValueError):
            virt_apfs.variant(probe=True, data_clone=True)

    def test_clone_drive(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d).resolve()
            src = folder / "original.img"
            src.write_bytes(gpt(512))
            spec = f"if=none,id=data,format=raw,readonly=on,file={src}"
            cmd = ["qemu", "-drive", spec]
            def copy_file(args, check):
                self.assertEqual(args[:3], ["/bin/cp", "-c", src])
                self.assertTrue(check)
                args[-1].write_bytes(src.read_bytes())
            with patch.object(data_clone.sp, "run", side_effect=copy_file):
                disk = data_clone.clone_drive(cmd, src, folder)
            self.assertFalse(src.samefile(disk))
            self.assertEqual(cmd[-1], f"if=none,id=data,format=raw,file={disk}")
            self.assertNotIn(str(src), " ".join(cmd))
            with self.assertRaises(ValueError):
                data_clone.clone_drive([spec], src, folder)

    def test_clone_conflicts(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d).resolve()
            src = folder / "original.img"
            src.write_bytes(gpt(512))
            spec = f"if=none,id=data,format=raw,readonly=on,file={src}"
            link = folder / "link"
            link.symlink_to(src)
            with patch.object(data_clone.sp, "run") as cp:
                for wrong in ([], [spec, spec], [spec, str(src)], [spec.replace("on,", "off,")]):
                    with self.assertRaises(ValueError):
                        data_clone.clone_drive(wrong, src, folder)
                with self.assertRaises(ValueError):
                    data_clone.clone_drive([spec], link, folder)
                cp.assert_not_called()
            for copy in (lambda path: os.link(src, path), lambda path: path.symlink_to(src),
                         lambda path: path.write_bytes(b""), lambda path: path.write_bytes(gpt(512))):
                cmd = [spec]
                with patch.object(data_clone.sp, "run", side_effect=lambda args, check: copy(args[-1])):
                    with self.assertRaises(ValueError):
                        data_clone.clone_drive(cmd, src, folder)
                self.assertEqual(cmd, [spec])
                (folder / "disposable.img").unlink()

    def test_clone_marker(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / data_clone.MARKER
            block = bytes((37*i + (i >> 8) + 11) % 256 for i in range(4096))
            for bad in (block[:-1], block + b"x", bytes(4096)):
                path.write_bytes(bad)
                with self.assertRaises(ValueError):
                    data_clone.verify_marker(path)
            path.write_bytes(block)
            data_clone.verify_marker(path)
            link = Path(d) / "link"
            link.symlink_to(path)
            with self.assertRaises(ValueError):
                data_clone.verify_marker(link)
            os.link(path, Path(d) / "alias")
            with self.assertRaises(ValueError):
                data_clone.verify_marker(path)

    def test_clone_wrong_volume(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            disk = folder / "disposable.img"
            disk.write_bytes(gpt(512))
            report = dict(image.inspect(disk), root=str(uuid4()), boot=str(uuid4()))
            path = folder / "volumes.json"
            path.write_text(json.dumps(dict(report, sector=4096)))
            with patch.object(image, "readonly") as attach:
                with self.assertRaises(ValueError):
                    data_clone.check_data(disk, folder, written=False)
                attach.assert_not_called()
            path.write_text(json.dumps(report))
            with patch.object(image, "readonly"), patch.object(image, "attached_group") as group, \
                    patch.object(data_clone.sp, "run") as mount:
                for root, boot, dev in ((str(uuid4()), report["boot"], "disk77s5"),
                                        (report["root"], str(uuid4()), "disk77s5"),
                                        (report["root"], report["boot"], "disk77")):
                    group.return_value = root, boot, {"Data": {"DeviceIdentifier": dev}}
                    with self.assertRaises(ValueError):
                        data_clone.check_data(disk, folder, written=False)
                mount.assert_not_called()

    def test_clone_offline_mount(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            disk = folder / "disposable.img"
            disk.write_bytes(gpt(512))
            group, root, volume = (str(uuid4()) for _ in range(3))
            roles = {"Data": dict(DeviceIdentifier="disk77s5", APFSVolumeUUID=volume)}
            report = dict(image.inspect(disk), root=root, boot=group)
            (folder / "volumes.json").write_text(json.dumps(report))
            with patch.object(image, "readonly"), patch.object(image, "attached_group", return_value=(root, group, roles)), \
                    patch.object(data_clone.sp, "run") as run, patch.object(image, "plist") as info, \
                    patch.object(os, "statvfs") as fs:
                def metadata(*args):
                    cmd = run.call_args.args[0]
                    self.assertEqual(cmd[:4], ["diskutil", "mount", "readOnly", "-mountPoint"])
                    self.assertEqual(cmd[-1], "disk77s5")
                    return dict(MountPoint=cmd[4], VolumeUUID=volume)
                info.side_effect = metadata
                fs.return_value.f_flag = 0
                with self.assertRaises(ValueError):
                    data_clone.check_data(disk, folder, written=False)
                self.assertEqual(run.call_args.args[0], ["diskutil", "unmount", "disk77s5"])
                fs.return_value.f_flag = os.ST_RDONLY
                data_clone.check_data(disk, folder, written=False)
                with self.assertRaises(FileNotFoundError):
                    data_clone.check_data(disk, folder, written=True)
                self.assertEqual(run.call_args.args[0], ["diskutil", "unmount", "disk77s5"])

    def test_snapshot(self):
        report,_,_,_=fixture()
        good=dict(SnapshotName=report["snapshot"],Purgeable=False)
        self.assertEqual(image.snapshot_name({"Sealed":"Yes"},[good]),good["SnapshotName"])
        for flag,rows in [(False,[good]),(True,[good,good]),(True,[]),(True,[dict(good,Purgeable=True)])]:
            with self.assertRaises(ValueError): image.snapshot_name({"Sealed":flag},rows)

    def test_root_hash_and_ticket(self):
        report,blob,auth,manifest=fixture()
        def parts(raw):
            return image.root_parts(raw,report["snapshot"],report["manifest"])
        data,_,ticket=parts(blob)
        self.assertEqual((data,ticket),(auth,manifest))
        for i in range(len(blob)):
            with self.subTest(length=i),self.assertRaises(ValueError): parts(blob[:i])
        for wrong in (blob.replace(b"isys",b"csys"),blob+bytes(1),blob.replace(b"IM4M",b"XXXX"),
                      blob.replace(auth,bytes(208)),blob.replace(b"IM4P",b"IMG4")):
            with self.assertRaises(ValueError):parts(wrong)

    def test_no_md0(self):
        report,blob,auth,_=fixture()
        tree=virt_apfs.boot_tree(b"fixture",report,blob)
        chosen=virt_apfs.profiles.parse_adt(tree)["children"]["chosen"]
        self.assertEqual(chosen["props"]["system-volume-auth-blob"],auth)
        self.assertEqual(chosen["children"]["boot-object-manifests"]["props"]["isys"],bytes(16))
        self.assertNotIn("RAMDisk",chosen["children"]["memory-map"]["props"])
        self.assertNotIn(b"rd=md0",virt_apfs.config())
        self.assertNotIn(b"initrd",virt_apfs.config())
        self.assertEqual(virt_apfs.config().count(b"[[entry]]"),1)
        for bad in (dict(report,root=report["boot"]), dict(report,manifest="00"*48),dict(report,auth="")):
            with self.assertRaises(ValueError):virt_apfs.boot_tree(b"fixture",bad,blob)

    def test_primary_and_backup(self):
        for sector in (512,4096):
            ok=gpt(sector)
            parts=image.layout(io.BytesIO(ok),len(ok),sector)
            self.assertEqual(parts["system"]["offset"],192*sector)
            self.assertNotIn("partition", parts["system"])
            identified=image.layout(io.BytesIO(ok),len(ok),sector,partition_ids=True)
            for role,slot in (("isc",0),("system",1)):
                start=2*sector+slot*128+16
                self.assertEqual(identified[role]["partition"],image.guid(UUID(bytes_le=bytes(ok[start:start+16]))))
            for i in (sector+12,2*sector+49,511*sector+16,64*sector+32,192*sector+37):
                with self.subTest(sector=sector,byte=i):
                    bad=ok.copy()
                    bad[i]^=1
                    with self.assertRaises(ValueError):image.layout(io.BytesIO(bad),len(bad),sector)

    def test_attached_image_with_matching_physical_clone(self):
        # The live T5 can be present when the desktop source is checked.
        isc, system, group = (str(uuid4()).upper() for _ in range(3))
        layout = {"isc": {"index": 1, "container": isc}, "system": {"index": 2, "container": system}}
        volumes = [dict(Roles=[r], APFSVolumeUUID=str(uuid4()), DeviceIdentifier=f"disk88s{i}")
                   for i, r in enumerate(("System", "Data", "Preboot"), 1)]
        containers = []
        for whole in ("disk22", "disk77"):
            containers.extend([
                dict(APFSContainerUUID=isc, PhysicalStores=[dict(DeviceIdentifier=whole+"s1")],
                     Volumes=[dict(Name=n) for n in ("xART", "iSCPreboot", "Hardware")]),
                dict(APFSContainerUUID=system, PhysicalStores=[dict(DeviceIdentifier=whole+"s2")],
                     Volumes=volumes if whole == "disk77" else [])])

        def info(*args):
            if args[1] == "apfs":
                return {"Containers": containers}
            v, = (v for v in volumes if v["DeviceIdentifier"] == args[-1])
            return dict(VolumeUUID=v["APFSVolumeUUID"], APFSVolumeGroupID=group)

        with patch.object(image, "plist", side_effect=info):
            self.assertEqual(image.attached_group("disk77", layout)[1], group)
            self.assertRaises(ValueError, image.attached_group, "disk99", layout)
            containers.append(containers[-1])
            self.assertRaises(ValueError, image.attached_group, "disk77", layout)

    def test_unique_group(self):
        group=str(uuid4())
        volumes=[dict(Roles=[r],APFSVolumeUUID=str(uuid4()),VolumeGroupUUID=group)
                 for r in ("System","Data","Preboot")]
        c=dict(APFSContainerUUID=str(uuid4()),PhysicalStores=[{"DeviceIdentifier":"disk77s2"}],
               Volumes=volumes)
        def check(candidate):
            return image.volume_group([candidate],c["APFSContainerUUID"].upper(),"disk77s2")
        self.assertEqual(check(c)[1],group.upper())
        for case in ("duplicate","locked","data","other","missing"):
            bad=copy.deepcopy(c)
            v=bad["Volumes"]
            if case=="duplicate": v.append(v[0])
            if case=="locked": v[1]["Locked"]=True
            if case=="data": v[1]["VolumeGroupUUID"]=str(uuid4())
            if case=="other": bad["PhysicalStores"][0]["DeviceIdentifier"]="disk0s1"
            if case=="missing": v.pop()
            with self.subTest(case=case),self.assertRaises(ValueError):check(bad)

    def test_cache(self):
        with tempfile.TemporaryDirectory() as t:
            p=Path(t)/"cache"
            module=struct.pack("<I16sI24s",2,uuid4().bytes,1,bytes(24))
            cache=struct.pack("<IIII",3,16,64,112)+module*3
            p.write_bytes(cache)
            self.assertEqual(image.check_cache(p)[1],3)
            for bad in (cache[:-1],cache[:6],cache[:8]+bytes(4)+cache[12:]):
                p.write_bytes(bad)
                with self.assertRaises(ValueError): image.check_cache(p)
