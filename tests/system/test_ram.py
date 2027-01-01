# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
import copy
import hashlib
import json
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import unittest
import zipfile
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path[:0] = [str(Path(__file__).resolve().parents[2] / folder) for folder in ("installer", "kernel", "userspace", "platform/smp")]
sys.path.insert(0,str(HERE))
from board import port,profile,PORTS
from fixture import captured_layout, make_disk, restore_capture
import package


def device():
    result = {"controllers":[],"external":[{"device":"T5","sector":512,"controller":"QCOM0F8B"}],
              "schema":"surface-2076-usb/v1","iort":[{"type":3,"base":"0x15000000","offset":48}]}
    for model,path,base,sid in PORTS:
        result["controllers"].append({"model":model,"acpi":path,"errorCode":0,
            "memory":[{"start":hex(base),"end":hex(base+0xffffe)}]})
        result["iort"].append({"path":path,"type":1,"coherent":0,"bits":40,
            "ids":[{"span":0,"flags":0,"output":hex(sid),"target":48}]})
    return result


class Topology(unittest.TestCase):
    def test_usb_hub_resume(self):
        for src in (ROOT/"tests/usb/hub.cpp", ROOT/"tests/usb/ep0.cpp", ROOT/"drivers/usb/test_hub_resume.cpp"):
            with self.subTest(source=src.name), tempfile.TemporaryDirectory() as tmp:
                exe = Path(tmp)/"hub"
                sp.run(["clang++","-std=c++17","-Wall","-Wextra","-Werror",
                        "-fsanitize=address,undefined","-fno-sanitize-recover=all",
                        src,"-o",exe],check=True)
                sp.run([exe],check=True)

    def test_dma_isolation(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe=Path(tmp)/"dma"
            sp.run(["clang++","-std=c++17","-Wall","-Wextra","-Werror",
                    "-fsanitize=address,undefined","-fno-sanitize-recover=all",
                    ROOT/"tests/usb/dma.cpp","-o",exe],check=True)
            sp.run([exe],check=True)
            disk=Path(tmp)/"data.raw"
            root=make_disk(disk,package.marker())
            result=sp.run([exe,disk],check=True,capture_output=True)
            self.assertIn(b"8192 bytes, no live mappings",result.stdout)
            with disk.open("r+b") as f:
                f.seek((root+31)*512+511)
                f.write(b"\x00")
            self.assertEqual(sp.run([exe,disk],capture_output=True).returncode,1)

    def test_either_measured_port(self):
        for i,(model,*_) in enumerate(PORTS):
            d=device()
            d["external"][0]["controller"]=model
            self.assertEqual(port(d),i)

    def test_wrong_or_ambiguous_routes(self):
        for section,path,bad in [
            ("controls",("memory",0,"start"),"0xA000000"),("controls",("errorCode",),10),
            ("node",("bits",),32),("node",("ids",0,"output"),"0x1460"),("node",("ids",0,"target"),49),
            ("node",("ids",0,"span"),1),("disk",("controller",),"QCOM0FEE"),("disk",("sector",),4096)]:
            d=device()
            entry={"node":d["iort"][1],"controls":d["controllers"][0],"disk":d["external"][0]}[section]
            for key in path[:-1]: entry=entry[key]
            entry[path[-1]]=bad
            with self.subTest(path=path),self.assertRaises(ValueError): port(d)
        for name in ("iort","controllers","external"):
            d=device()
            d[name].append(copy.deepcopy(d[name][0]))
            with self.assertRaises(ValueError): port(d)

    def test_single_entry(self):
        for i in (0,1,2,3):
            self.assertIn(b'default = "m5"',package.menu(i))
            self.assertEqual(package.menu(i).count(b"[[entry]]"),1)
            self.assertIn(b'id = "m5"',package.menu(i))
            self.assertNotIn(b'[0]',package.menu(i))
        self.assertEqual(len({package.args(i) for i in range(4)}),4)
        self.assertIn(b"active USB",package.menu(3))
        self.assertNotIn(b"active USB",package.menu(0))
        self.assertNotIn("surface-m5-urs1=1",package.args(3).split())
        self.assertIn(b"surface-m5-urs1=1",package.menu(3,urs1=True))
        for port_number in (0,1,2):
            with self.assertRaises(ValueError):
                package.args(port_number,urs1=True)

    def test_storage_needs_exact_host_and_aperture(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/"input.json"
            options=SimpleNamespace(virt=False,storage=p)
            data=device()
            for length in ("0","0x1000","0x200000","0x100000"):
                data["iort"][0]["length"]=length
                p.write_text(json.dumps(data))
                if length=="0x100000":
                    self.assertEqual(profile(options)[0],3)
                else:
                    with self.assertRaises(ValueError):profile(options)
            data["external"][0]["controller"]="QCOM0F8C"
            p.write_text(json.dumps(data))
            with self.assertRaises(ValueError):profile(options)


class Display(unittest.TestCase):
    def test_bgra_cursor(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "scanout"
            sp.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    ROOT / "tests/display/scanout.cpp", "-o", exe], check=True)
            sp.run([exe], check=True)


class Reader(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp=tempfile.TemporaryDirectory()
        cls.exe=Path(cls.temp.name)/"reader"
        sp.run(["clang","-std=c11","-Wall","-Wextra","-Werror","-g","-fsanitize=address,undefined",
                "-fno-sanitize-recover=all",HERE/"readback.c","-o",cls.exe],check=True)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def setUp(self):
        self.file=Path(self.temp.name)/"test.raw"
        self.root=make_disk(self.file,package.marker())

    def tearDown(self):
        self.file.unlink()

    def check(self,code):
        r=sp.run([self.exe,self.file],capture_output=True)
        self.assertEqual(r.stderr,b"")
        self.assertEqual(r.returncode,code)

    def test_fragmented_file(self):
        self.check(0)

    def test_backup_layout(self):
        with self.file.open("rb") as f:
            a=f.read(34*512)
            f.seek(-33*512,2)
            b=f.read()
        self.assertEqual(captured_layout(a,b), self.file.stat().st_size)
        for i in (450,510,512,528,544,1040):
            bad=bytearray(a)
            bad[i]^=1
            with self.assertRaises(ValueError): captured_layout(bad,b)
        with self.assertRaises(ValueError): captured_layout(a, b[:-1])
        with self.assertRaises(ValueError): captured_layout(a, b[:-432]+bytes(432))

    def test_reject_incomplete_capture(self):
        folder=Path(self.temp.name)
        archive=folder/"bad.zip"
        out=folder/"restored.raw"
        with zipfile.ZipFile(archive,"w") as z:
            z.writestr("primary.bin",bytes(34*512))
            z.writestr("secondary.bin",bytes(33*512))
            z.writestr("esp.bin",bytes(512))
        for digest in ("00"*32,hashlib.sha256(archive.read_bytes()).hexdigest()):
            archive.with_suffix(".hash").write_text(digest)
            with self.assertRaises(ValueError): restore_capture(out,archive)
            self.assertFalse(out.exists())

    def test_corrupt(self):
        for lba,idx in [(1,0),(1,16),(2,160),(34-1,400),(32768,13),(32768,36),
                        (32768+32,12),(32768+32+1024,20),(self.root,0),(self.root,28),
                        (self.root+8,0),(self.root+31,511)]:
            with self.subTest(sector=lba,offset=idx),self.file.open("r+b",buffering=0) as fd:
                pos=lba*512+idx
                fd.seek(pos)
                orig=fd.read(1)
                fd.seek(pos)
                fd.write(bytes([orig[0]^1]))
                self.check(1)
                fd.seek(pos)
                fd.write(orig)

    def test_truncation(self):
        with self.file.open("r+b") as fd: fd.truncate((self.root+31)*512+511)
        self.check(1)
