# SPDX-License-Identifier: MIT
"""The NPU: its start and first answer on a model of the chip, what the driver must keep to, and its installation."""
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
UPSTREAM = ROOT / "third_party/snapdragon-hackintosh/stage1-kc"
FIRMWARE = ROOT / "build/surface-m7/npu/firmware"
sys.path.insert(0, str(ROOT / "installer"))
import npu  # noqa: E402


def code(path):
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", (ROOT / path).read_text(), flags=re.S)


def image(at, room, more=b""):
    """An image with one piece, MORE, that takes ROOM bytes from AT on."""
    head = 52 + 32
    return (b"\x7fELF\1\1\1" + bytes(9) + struct.pack("<HHIIIIIHHHHHH", 2, 164, 1, at, 52, 0, 0, 52, 32, 1, 0, 0, 0)
            + struct.pack("<8I", 1, head, at, at, len(more), room, 0x8000005, 4096) + more)


class Npu(unittest.TestCase):
    def test_start(self):
        """Votes, secure world, SMMU, shared memory, link and one call, and every step failing; with the owner's firmware too where it is."""
        flags = ["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
        parts = [UPSTREAM / f"native-display/{n}.c" for n in ("QcomMdt", "QcomRpmh", "QcomSmem", "QcomSmp2p", "QcomGlink")] + [UPSTREAM / "native-cdsp/X1ECdspCore.c"]
        with tempfile.TemporaryDirectory() as work:
            running = [subprocess.Popen(["clang", "-std=c11", *flags, "-c", str(p), "-o", f"{work}/{p.stem}.o"]) for p in parts]
            running.append(subprocess.Popen(["clang++", "-std=c++17", *flags, "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-Wno-missing-field-initializers",
                                             "-c", str(ROOT / "tests/npu/start.cpp"), "-o", f"{work}/start.o"]))
            self.assertEqual([r.wait() for r in running], [0] * len(running))
            subprocess.run(["clang++", *flags, *map(str, Path(work).glob("*.o")), "-o", f"{work}/start"], check=True)
            real = [str(FIRMWARE / n) for n in npu.FILES]
            print(subprocess.run([f"{work}/start", *(real if all(Path(r).is_file() for r in real) else [])], check=True, timeout=60, capture_output=True, text=True).stdout)

    def test_order(self):
        """Not before the system has settled, and not after a start that broke off."""
        text = code("drivers/npu/SurfaceNpu.cpp")
        begin = text[text.index("int SurfaceNpu::begin()"):text.index("void SurfaceNpu::refused(")]
        order = [begin.index(w) for w in ("b.open(", "Trail::wait()", "image[0].open(", "uptimeMs() < after", ".may()", "Begin::run(")]
        self.assertEqual(order, sorted(order))
        self.assertIn("after = 90000", text)
        # One with an open link is never stopped (AdspStart.h); and no program finds the driver yet.
        run = text[text.index("void SurfaceNpu::run()"):text.index("IOReturn SurfaceNpu::ending(")]
        self.assertEqual(text.count("dsp.stop()"), 1)
        self.assertLess(run.index("!p->dsp.running"), run.index("dsp.stop()"))
        self.assertNotIn("newUserClient", text)
        self.assertNotIn("registerService", text)

    def test_shared_rails(self):
        """The rails that the display needs as well never lose their vote by the NPU."""
        text = code("drivers/npu/NpuStart.h")
        self.assertIn("rails = 3, stay = 2", text)
        self.assertIn('i == 0 ? "cx.lvl" : i == 1 ? "mxc.lvl" : "nsp.lvl"', text)
        self.assertIn("for (unsigned i = on ? 0 : Which::stay; i < Which::rails; ++i)", code("drivers/audio/AdspStart.h"))

    def test_installation(self):
        """The script on a folder of its own instead of the system's: brings two files, notices a broken one, and takes only those away."""
        with tempfile.TemporaryDirectory() as work:
            work = Path(work)
            owner, system = work / "owner", work / "system"
            owner.mkdir()
            (owner / "cdsp_dtbs.elf").write_bytes(image(0x91900000, 0x1000))
            for wrong, says in ((image(0x8b900000, 0x1000, b"GLYMUR"), "not for this machine"), (image(0x8d900000, 0x4001000, b"GLYMUR"), "not for this machine"),
                                (image(0x8d900000, 0x1000, b"HAMOA"), "another chip"), (b"MZ" + bytes(200), "not an image")):
                (owner / "qccdsp8480.mbn").write_bytes(wrong)
                with self.assertRaisesRegex(ValueError, says):
                    npu.prepare(work, owner)
            (owner / "qccdsp8480.mbn").write_bytes(image(0x8d900000, 0x4000000, b"GLYMUR"))
            self.assertEqual(npu.prepare(work, owner), 2)
            folder = work / "npu"
            text = (folder / "npu.sh").read_text()
            for a, b in (("/private/var/db", f"{system}/db"), ('"$(id -u)" = 0', "0 = 0"), ("chown root:wheel", "true")):
                self.assertIn(a, text)
                text = text.replace(a, b)
            (folder / "npu.sh").write_text(text)

            def run(*args):
                r = subprocess.run(["sh", folder / "npu.sh", *args], capture_output=True, text=True)
                return r.returncode, r.stdout + r.stderr
            self.assertEqual(run()[0], 0)
            self.assertFalse(system.exists())
            result, said = run("--install")
            self.assertEqual((result, "PASS" in said), (0, True), said)
            there = system / "db/surface-2076"
            self.assertEqual(sorted(p.name for p in there.iterdir()), sorted(npu.FILES))
            (there / "qcadsp8480.mbn").write_bytes(b"of another driver")
            self.assertEqual(run("--install")[1].count("the same already"), 2)
            (folder / "qccdsp8480.mbn").write_bytes(b"x")
            result, said = run("--install")
            self.assertEqual((result, "did not arrive whole" in said), (1, True))
            self.assertEqual((there / "qccdsp8480.mbn").read_bytes(), (owner / "qccdsp8480.mbn").read_bytes())
            self.assertEqual(run("--remove")[0], 0)
            self.assertEqual([p.name for p in there.iterdir()], ["qcadsp8480.mbn"])


if __name__ == "__main__":
    unittest.main()
