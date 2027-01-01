# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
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

GPU = Path(__file__).resolve().parents[2] / "drivers/gpu"
HOST = runpy.run_path(str(GPU / "metal_host.py"))
FW = runpy.run_path(str(GPU / "firmware.py"))


class MetalTests(unittest.TestCase):
    @unittest.skipUnless(os.uname().sysname == "Darwin", "CommonCrypto and clang required")
    def test_air_library_extraction(self):
        import subprocess
        # Exercise the same parser used by the plug-in. No vendor libraries,
        # shader binaries, or LLVM runtime are required for the negative cases.
        code = r"""
#include "SurfaceLibrary.h"
#include <cassert>
#include <fstream>
#include <iterator>
#include <string>
using namespace surface29::library;
int main(int argc,char **argv) {
    for (int i=1;i<argc;i++) {
        std::ifstream file(argv[i],std::ios::binary);
        std::string raw((std::istreambuf_iterator<char>(file)),{});
        Span in{(const Byte *)raw.data(),raw.size()},bc{};
        Status container;
        auto status=extract(in,"a",0,bc,container);
        if (i<=4) {
            assert(status==(i==1 ? Thin:i==2 ? Wrapped:Fat));
            assert(bc.n==12 && !memcmp(bc.p,"BC\xc0\xde",4));
            assert(extract(in,"a",1,bc,container)==Stage && !bc.p);
            assert(extract(in,"b",0,bc,container)==NotFound && !bc.p);
        } else assert(status>Wrapped && !bc.p);
    }
}
"""
        def tag(name, value):
            return name + struct.pack("<H",len(value)) + value

        bc=b"BC\xc0\xde"+bytes(8)
        wrapper=struct.pack("<5I",0x0b17c0de,0,20,len(bc),0xffffffff)+bc

        def library(module=wrapper, extra=b"", repeat=1, offset=0):
            fields=(tag(b"NAME",b"a\0")+tag(b"TYPE",b"\0")+
                    tag(b"HASH",hashlib.sha256(module).digest())+
                    tag(b"OFFT",struct.pack("<QQQ",0,0,offset))+
                    tag(b"MDSZ",struct.pack("<Q",len(module)))+extra+b"ENDT")
            info=(struct.pack("<I",4+len(fields))+fields)*repeat
            start=92+len(info)
            return (struct.pack("<4sHHH6x9Q",b"MTLB",0x8001,2,9,start+len(module),
                                88,len(info),start,0,start,0,start,len(module))+
                    struct.pack("<I",repeat)+info+module)

        def fat(data,cpu=0x1000017,sub=13,wide=False,repeat=1):
            entry=">IIQQII" if wide else ">5I"
            at=8+repeat*struct.calcsize(entry)
            return (struct.pack(">II",0xcafebabe+wide,repeat)+
                    struct.pack(entry,cpu,sub,at,len(data),0,*([0] if wide else []))*repeat+data)

        lib=library()
        samples=[lib,b"XPC"+library(bc),fat(lib),fat(lib,wide=True),fat(lib,cpu=0x1000013),
                 fat(lib,sub=12),fat(lib,repeat=2),library(repeat=2),library(extra=tag(b"TYPE",b"\0")),
                 library(offset=(1<<64)-1),library(wrapper[:12]+b"\xff"*4+wrapper[16:]),
                 library(b"xxxx"),lib[:-1]+b"a",lib[:72]+b"\xff"*8+lib[80:],
                 bytes(4097)+lib,b"XPC"+lib+lib,lib[:88]+b"\xff"*4+lib[92:]]
        samples.extend(lib[:i] for i in range(len(lib)))
        with tempfile.TemporaryDirectory() as d:
            out=Path(d)
            subprocess.run(["clang++","-std=c++20","-x","c++","-I",GPU/"metal-plugin",
                            "-fsanitize=address,undefined","-fno-sanitize-recover=all",
                            "-o",out/"library","-"],input=code.encode(),check=True)
            files=[]
            for i,sample in enumerate(samples):
                f=out/str(i)
                f.write_bytes(sample)
                files.append(f)
            subprocess.run([out/"library",*files],check=True)

    def test_air_telemetry_transport(self):
        import subprocess
        overlay=(GPU/"metal-plugin/SurfaceBlit.h").read_text()
        sender=overlay[overlay.index("static bool reportPipelines("):overlay.index("static void watch(")]
        # Use the actual MIG encoder on Mac, no connection to any driver.
        checks=r"""
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#ifdef __APPLE__
#include <mach/mig_errors.h>
#include <IOKit/IOKitLib.h>
#else
using io_connect_t=unsigned;
constexpr int KERN_SUCCESS=0;
#endif
static std::atomic<unsigned> airCounts[32]{},pipeCounts[16]{},masks[16]{};
static unsigned tries;
static int sendCounts(io_connect_t port,unsigned key,const uint64_t *v,unsigned n,void *,void *) {
    assert(port==0 && (key==22 || key==23 || key==24 || key==25 || key==26 || key==27 || key==28 || key==29 || key==30 || key==31) && n==16);
#ifdef __APPLE__
    assert(IOConnectCallScalarMethod(MACH_PORT_NULL,key,v,n,nullptr,nullptr)==MACH_SEND_INVALID_DEST);
    uint64_t tooMany[17]{};
    assert(IOConnectCallScalarMethod(MACH_PORT_NULL,key,tooMany,17,nullptr,nullptr)==MIG_ARRAY_TOO_LARGE);
#endif
    if (key==26) {
        if (v[0]==1) {masks[0].fetch_or(2);return 1;}
        assert(v[0]==3 && v[15]==0x80000000u);return 0;
    }
    if (key==31) {assert(v[15]==(37ULL<<32));return KERN_SUCCESS;}
    if (key==30) {assert(v[15]==(35ULL<<32));return KERN_SUCCESS;}
    if (key==29) {assert(v[15]==(33ULL<<32));return KERN_SUCCESS;}
    if (key==28) {assert(v[15]==(31ULL<<32));return KERN_SUCCESS;}
    if (key==27) {assert(v[15]==(29ULL<<32));return KERN_SUCCESS;}
    if (key==25) {assert(v[15]==(17ULL<<32));return KERN_SUCCESS;}
    if (key==24) {assert(v[15]==321);return KERN_SUCCESS;}
    if (key==23) {
        assert(v[15]==65535 && !v[0]);
        ++pipeCounts[15];
        return KERN_SUCCESS;
    }
    ++tries;
    if (tries==1) return 1;
    if (tries==2) {
        for (unsigned i=0;i<32;i++)
            assert(unsigned(v[i/2]>>(32*(i%2)))==(i==0 ? 65535:i+1+unsigned(i==31)));
        ++airCounts[7]; // concurrent producer
    } else assert(v[0]==2 && v[3]==(1ULL<<32));
    return 0;
}
#define IOConnectCallScalarMethod sendCounts
""" + sender + """
int main() {
    std::atomic<unsigned> route[32]{};
    route[31]=37;
    assert(reportAIR(0,31,route) && !route[31]);
    route[31]=35;
    assert(reportAIR(0,30,route) && !route[31]);
    route[31]=33;
    assert(reportAIR(0,29,route) && !route[31]);
    route[31]=31;
    assert(reportAIR(0,28,route) && !route[31]);
    route[31]=29;
    assert(reportAIR(0,27,route) && !route[31]);
    route[31]=17;
    assert(reportAIR(0,25,route) && !route[31]);
    route[30]=321;
    assert(reportAIR(0,24,route) && !route[30]);
    assert(!reportPipelines(0));
    pipeCounts[15]=65536;
    assert(reportPipelines(0) && pipeCounts[15]==2);
    assert(!reportAIR(0));
    for (unsigned i=0;i<32;i++) airCounts[i]=i+1;
    airCounts[0]=65537;
    assert(reportAIR(0) && airCounts[0]==65537 && airCounts[31]==33);
    assert(reportAIR(0) && airCounts[0]==2 && airCounts[7]==1);
    assert(reportAIR(0) && !reportAIR(0) && tries==3);
    masks[0]=1;masks[15]=0x80000000u;
    assert(reportMasks(0) && masks[0]==3 && reportMasks(0) && !reportMasks(0));
}
"""
        with tempfile.TemporaryDirectory() as directory:
            binary=Path(directory)/"telemetry"
            libs=["-framework","IOKit"] if os.uname().sysname=="Darwin" else []
            subprocess.run(["clang++","-std=c++17","-x","c++","-",*libs,"-o",binary],
                           check=True,input=checks,text=True)
            subprocess.run([binary],check=True)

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
            for name in (FW["TRIANGLE"], FW["WINDOW"], FW["LAYER"], FW["PROGRAM"]):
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
        self.assertEqual(len(data), 4*1235*4 + 768 + 4864)
        for blend in range(4):
            base = 0x10060000 + blend*0x8000
            ib = struct.unpack_from("<1235I", data, blend*1235*4)
            self.assertEqual((ib[352], ib[360]), (0x12800000, 0x12800000))
            self.assertEqual((ib[508], ib[537]), (base+0x6000, base+0x6800))
            self.assertEqual((ib[905], ib[968]), (blend & 1, 6))
            self.assertEqual((ib[1008], ib[1104], ib[1106]), (0x10080000, 0x10080000, 0x11000000))
            self.assertEqual((ib[1205], ib[1207]), (base+0x4000, 994))

    @unittest.skipUnless(os.environ.get("SURFACE_M7_FIRMWARE"), "local X2-85 capture required")
    def test_program_destinations(self):
        root = Path(os.environ["SURFACE_M7_FIRMWARE"])
        FW["prepare"](root)
        data = (root / FW["PROGRAM"]).read_bytes()
        self.assertEqual(len(data), 4*1235*4 + 512 + 11776)
        # The buffer table follows the longer command list, 64-byte aligned.
        private = {0x12800000, 0x10080000, 0x11000000}
        for blend in range(4):
            base = 0x10090000 + blend*0xc000
            ib = struct.unpack_from("<1235I", data, blend*1235*4)
            self.assertEqual((ib[352], ib[360]), (0x12800000, 0x12800000))
            self.assertEqual((ib[1205], ib[1207]), (base+0x4000, 996))
            self.assertEqual([v for v in ib if v in (base+0x6000, base+0x8000)], [base+0x6000, base+0x8000])
            self.assertEqual(private-set(ib), set())
            for other in range(4):
                other = 0x10090000 + other*0xc000
                self.assertTrue(other == base or not any(other <= v < other+0xc000 for v in ib))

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
