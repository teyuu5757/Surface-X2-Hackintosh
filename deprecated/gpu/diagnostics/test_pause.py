# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "diagnostics"))
import pause_report as pause  # noqa: E402

SAID = """SurfaceNative route: the Adreno device is open
SurfaceNative slow: at=1100000 us=20100 op=xm2v_texture_new
SurfaceNative pause: at=1100000 us=48000 stacks=3
SurfaceNative stack: ms=12 thread=259 running=1 calls=QuartzCore+1a2b(CA::OGL::render(x, y)) | SkyLight+44(Compositor<int>::go) | dyld+9(start)
SurfaceNative stack: ms=15 thread=259 running=1 calls=QuartzCore+1a2f(CA::OGL::render(x, y)) | SkyLight+44() | dyld+9(start)
SurfaceNative stack: ms=15 thread=300 running=0 calls=libsystem_kernel.dylib+8(mach_msg2_trap) | SkyLight+99(wait)
SurfaceNative stack: ms=99 thread=1 running=1 calls=stray+0(not of a pause)
SurfaceNative pause: at=3000000 us=30000 stacks=2
SurfaceNative stack: ms=21 thread=259 running=0 calls=libsystem_kernel.dylib+8(mach_msg2_trap) | CoreFoundation+10(__CFRunLoopRun) | SkyLight+7(run)
SurfaceNative stack: ms=24 thread=259 running=0 calls=libsystem_kernel.dylib+8(mach_msg2_trap) | CoreFoundation+10(__CFRunLoopRun) | SkyLight+7(run)
SurfaceNative route: copies: at=1000000 commits=1 to-image 1, 0 KiB; to-buffer 2, 256 KiB; image-to-image 1, 0 KiB
SurfaceNative route: copies: at=11000000 commits=601 to-image 241, 2509440 KiB; to-buffer 2, 256 KiB; image-to-image 3, 2048 KiB
SurfaceNative route: copies: at=21000000 commits=1201 to-image 241, 2509440 KiB; to-buffer 5, 7424 KiB; image-to-image 3, 2048 KiB
SurfaceNative route: copies: at=21000000 commits=1201 to-image 0, 0 KiB; to-buffer 0, 0 KiB; image-to-image 0, 0 KiB
"""
LEVELS = """Surface M61 cpulevels n=0 from=0 a0=0 a1=1 a2=2 a3=3 a4=4 a5=5 a6=6 a7=7 k0=355200 k1=902400 k2=1056000 k3=1209600 k4=1363200 k5=1536000 k6=1651200 k7=1785600
Surface M61 cpumoves t0=1000 p0=1 t1=1090 p1=7 t2=1095 p2=100 t3=0 p3=0 t4=0 p4=0 t5=0 p5=0 t6=0 p6=0 t7=0 p7=0
"""


class PauseTests(unittest.TestCase):
    def test_late_frame(self):
        slow, pauses = pause.native(SAID)
        self.assertEqual((len(slow), len(pauses), len(pauses[0]["stacks"])), (1, 2, 3))
        self.assertEqual(pauses[0]["stacks"][0]["calls"][0], ("QuartzCore", 0x1a2b, "CA::OGL::render(x, y)"))
        cpu = pause.levels(LEVELS)
        self.assertEqual(cpu[0], [(1000, 902), (1090, 1785)])
        self.assertEqual((pause.clock(cpu[0], 1100), pause.clock(cpu[0], 1200), pause.clock(cpu[0], 900)), ((1785, 902), (1785, 1785), None))
        drag = dict(start=1000000, end=2000000, display_hz=120,
                    frames=[[1, 1091600, 1100000], [2, 1099900, 1108300], [3, 1148200, 1158300], [4, 1156500, 1166600]])
        found = pause.lay(drag, slow, pauses, cpu)
        self.assertEqual((found["frames"], found["late"], found["late_by_windowserver"]), (4, 1, 1))
        late, = found["pauses"]
        self.assertEqual((late["at_s"], late["gap_ms"], late["handed_over_ms"]), (0.11, 50.0, 48.3))
        self.assertEqual(late["slow"], [dict(op="xm2v_texture_new", ms=20.1)])
        self.assertEqual(late["cpu"][0], (1785, 902))
        self.assertEqual([d["seen"] for d in late["doing"]], [1, 1])
        self.assertIn("QuartzCore:CA::OGL::render(x, y) < SkyLight:Compositor", late["doing"][0]["calls"])

    def test_standing_and_copies(self):
        _, pauses = pause.native(SAID)
        found = pause.standing(pauses)
        self.assertEqual((found["pauses"], found["ms"], found["running_samples"], found["waiting_samples"], found["only_waiting"]), (2, 78, 2, 3, 1))
        self.assertEqual(found["waiting"][0], dict(seen=2, calls="CoreFoundation:__CFRunLoopRun < SkyLight:run"))
        # What the driver copied between two lines; a line that counts backwards (another process's, a new start) begins anew.
        first, second = pause.copies(SAID)
        self.assertEqual((first["seconds"], first["commits"], first["to_image"]), (10.0, 600, dict(copies=240, mib=2450.6, kib_a_commit=4182.4)))
        self.assertEqual((second["to_image"]["copies"], second["to_buffer"], first["image_to_image"]), (0, dict(copies=3, mib=7.0), dict(copies=2, mib=2.0)))

    def test_shapes(self):
        said = ("SurfaceNative route: copied: at=1000000 0:28:2614x1024x1*40 2:28:122x122x1*120\n"
                "SurfaceNative route: copied: at=2000000 2:28:122x122x1*80 1:41:64x64x2*1\nSurfaceNative route: copied: at=3000000\n")
        found = pause.shapes(said)
        self.assertEqual([(f["way"], f["size"], f["times"]) for f in found],
                         [("buffer to image", "2614x1024x1", 40), ("image to image", "122x122x1", 200), ("image to buffer", "64x64x2", 1)])
        self.assertEqual((found[0]["format"], found[0]["mpixels"]), (28, 107.1))

    def test_moves(self):
        import report
        good = LEVELS.splitlines()[1]
        self.assertEqual(report.decode(good)[1]["moves"][2], dict(at_ms=1095, cluster=1, place=0))
        for bad in (good.replace("t1=1090", "t1=990"), good.replace("p1=7", "p1=250"), good.replace("p1=7", "p1=40"),
                    good.replace("t2=1095", "t2=0"), good.replace("t0=1000 p0=1 t1=1090 p1=7 t2=1095 p2=100", "t0=0 p0=0 t1=0 p1=0 t2=0 p2=0")):
            self.assertIsNone(report.decode(bad), bad)


if __name__ == "__main__":
    unittest.main()
