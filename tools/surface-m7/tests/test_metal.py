# SPDX-License-Identifier: MIT
"""Independent host checks for the private M7 SnapMetal workload."""
import hashlib
import os
from pathlib import Path
import runpy
import shutil
import struct
import tempfile
import unittest
from unittest.mock import patch

GPU = Path(__file__).resolve().parents[1]
HOST = runpy.run_path(str(GPU / "metal_host.py"))
FW = runpy.run_path(str(GPU / "firmware.py"))


class MetalTests(unittest.TestCase):
    def test_windowserver_plane_layout(self):
        import subprocess
        overlay=(GPU/"metal-plugin/SurfaceRender.h").read_text()
        helper=overlay[overlay.index("static unsigned storeLayout("):overlay.index("static void stored(")]
        checks="""
int main() {
    const unsigned n=2880*1920*4, bgra=0x42475241, plane=0x26424741;
    assert(storeLayout(true,false,bgra,0,11520,4,n)==1);
    for (unsigned bpe:{1u,4u,1024u}) {
        assert(storeLayout(true,false,plane,2,11520,bpe,n)==2);
        assert(storeLayout(true,false,plane,2,184320,bpe,n)==3);
    }
    assert(storeLayout(false,false,bgra,0,11520,4,n)==4);
    assert(storeLayout(true,true,bgra,0,11520,4,n)==4);
    assert(storeLayout(true,false,plane,2,11520,4,n-1)==5);
    assert(storeLayout(true,false,plane,2,11536,4,n)==6);
    assert(storeLayout(true,false,plane,2,184320,2,n)==6);
    assert(storeLayout(true,false,plane,0,11520,4,n)==7);
    assert(storeLayout(true,false,0,1,11520,4,n)==7);
}
"""
        with tempfile.TemporaryDirectory() as directory:
            binary=Path(directory)/"plane"
            prefix="#include <cstdint>\n#include <cstddef>\n#include <cassert>\n#include <initializer_list>\n"
            subprocess.run(["clang++","-std=c++17","-x","c++","-","-o",binary],check=True,
                           input=prefix+helper+checks,text=True)
            subprocess.run([binary],check=True)

    def test_reference(self):
        ref = HOST["reference"]
        image = [ref(x, y) for y in range(64) for x in range(64)]
        self.assertEqual(image.count(0xffff4020), 1152)
        self.assertEqual(image.count(0xff4080bf), 2944)
        # Independent BGRA8 readback from the host Mac, not input to the GPU.
        self.assertEqual(hashlib.sha256(struct.pack("<4096I", *image)).hexdigest(),
                         "f75251e0f6637872dae0ac8b28f561e578ad250d85115ceafecb5646ecf2a105")

    def test_no_unpinned_program(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            header = root / "GpuImages.h"
            for name in (FW["TRIANGLE"], FW["WINDOW"], FW["LAYER"]):
                spec = FW["IMAGES"][name]
                size = spec[0]
                with self.subTest(name=name), patch.dict(FW["IMAGES"], {name: spec}, clear=True):
                    for blob in (None, bytes(size-1), bytes(size), bytes(size+1)):
                        if blob is not None:
                            (root / name).write_bytes(blob)
                        with self.assertRaisesRegex(ValueError, name):
                            FW["prepare"](root, header)
                        self.assertFalse(header.exists())

    @unittest.skipUnless(os.environ.get("SURFACE_M7_FIRMWARE"), "local X2-85 capture required")
    def test_layer_destinations(self):
        root = Path(os.environ["SURFACE_M7_FIRMWARE"])
        FW["prepare"](root)
        data = (root / FW["LAYER"]).read_bytes()
        self.assertEqual(len(data), 2*1235*4 + 768 + 3328)
        for blend in (0, 1):
            base = 0x10060000 + blend*0x8000
            ib = struct.unpack_from("<1235I", data, blend*1235*4)
            self.assertEqual((ib[352], ib[360]), (0x12800000, 0x12800000))
            self.assertEqual((ib[508], ib[537]), (base+0x6000, base+0x7000))
            self.assertEqual((ib[905], ib[968]), (blend, 6))
            self.assertEqual((ib[1008], ib[1104], ib[1106]), (0x10070000, 0x10070000, 0x11000000))
            self.assertEqual((ib[1205], ib[1207]), (base+0x4000, 994))

    @unittest.skipUnless(os.environ.get("SURFACE_M7_FIRMWARE"), "local X2-85 capture required")
    def test_indexed_window_destinations(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            for name in FW["IMAGES"]:
                shutil.copyfile(Path(os.environ["SURFACE_M7_FIRMWARE"])/name,root/name)
            FW["prepare"](root)
            f=root/FW["WINDOW"]
            raw=f.read_bytes()
            for i,output in enumerate((0x12800000,0x15800000,0x17000000)):
                base=0x10048000+0x8000*i
                ib=struct.unpack_from("<1219I",raw,4*i*1219)
                self.assertEqual([ib[n] for n in (352,360,465)],[output]*3)
                self.assertEqual(ib[1088],0x19000000)
                self.assertEqual(ib[1052:1055],(0x504,1,3))
                self.assertEqual((ib[588],ib[617],ib[1056]),(base+0x6000,base+0x7000,base+0x7800))
                self.assertEqual((ib[1189],ib[1191]),(base+0x4000,1084))
                at=4*(1219*i+352)
                f.write_bytes(raw[:at]+bytes([raw[at]^1])+raw[at+1:])
                with self.assertRaisesRegex(ValueError,FW["WINDOW"]):
                    FW["prepare"](root)

    @unittest.skipUnless(os.environ.get("SURFACE_M7_FIRMWARE"), "local X2-85 capture required")
    def test_immutable_package(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name in FW["IMAGES"]:
                shutil.copyfile(Path(os.environ["SURFACE_M7_FIRMWARE"]) / name, root / name)
            FW["prepare"](root)
            f = root / FW["TRIANGLE"]
            b = f.read_bytes()
            ib = struct.unpack_from("<1080I", b)
            self.assertEqual(ib.count(0xcc900db0), 2)
            self.assertEqual(ib[1052:1055], (0x184, 1, 3))
            # Low descriptor flags and the inline UBO length survive relocation.
            self.assertEqual(ib[1050], 0x300000)
            for indices, base in (((208, 212), 0x10028000),
                                  ((1011, 1018, 1025, 1032, 1039), 0x10028003),
                                  ((352, 360, 465), 0x1003d000), ((588,), 0x1002e000),
                                  ((617,), 0x1002f000), ((1049,), 0x1002e180)):
                self.assertTrue(all(ib[i] == base for i in indices))
            for at in (0, 4*1080, 4*1115, 4*1307):
                f.write_bytes(b[:at] + bytes([b[at] ^ 1]) + b[at+1:])
                with self.assertRaisesRegex(ValueError, FW["TRIANGLE"]):
                    FW["prepare"](root)
