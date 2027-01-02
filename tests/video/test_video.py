# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The video unit: its start and its engine on a model of the chip, the parts of the driver that must stay as they are, and its installation."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
UPSTREAM = ROOT / "third_party/snapdragon-hackintosh/stage1-kc"
sys.path.insert(0, str(ROOT / "installer"))
import video  # noqa: E402


def code(path):
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", (ROOT / path).read_text(), flags=re.S)


def patched(work, folder, files):
    """Upstream's files with our changes to them, which must fit to the letter."""
    for p in files.iterdir():
        if p.is_file():
            shutil.copyfile(p, Path(work) / p.name)
    for change in sorted((ROOT / folder).glob("*.patch")):
        subprocess.run(["patch", "-s", "-F", "0", "-p1", "-d", work, "-i", str(change)], check=True)


class Video(unittest.TestCase):
    def test_models(self):
        """Power, clocks, SMMU, firmware (start.cpp), and sessions, errors and resets with a firmware that answers (engine.cpp)."""
        flags = ["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
        with tempfile.TemporaryDirectory() as work:
            patched(work, "drivers/video/patches", UPSTREAM / "native-video")
            parts = [UPSTREAM / "native-display/QcomMdt.c", UPSTREAM / "native-display/QcomRpmh.c", UPSTREAM / "native-video/X1EVpu33Hfi.c"]
            running = [subprocess.Popen(["clang", "-std=c11", *flags, "-c", str(p), "-o", f"{work}/{p.stem}.o"]) for p in parts]
            for name, more in (("start", ["-Werror"]), ("engine", ["-Wno-unused-function", "-Wno-missing-field-initializers"])):
                running.append(subprocess.Popen(["clang++", "-std=c++17", *flags, "-Wall", "-Wextra", "-Wno-unused-parameter", *more, "-I", str(ROOT / "tests/video/kernel"), "-I", work,
                                                 "-c", str(ROOT / f"tests/video/{name}.cpp"), "-o", f"{work}/{name}.o"]))
            self.assertEqual([r.wait() for r in running], [0] * 5)
            for name, objects in (("start", ("QcomMdt", "QcomRpmh")), ("engine", ("QcomMdt", "QcomRpmh", "X1EVpu33Hfi"))):
                subprocess.run(["clang++", *flags, f"{work}/{name}.o", *(f"{work}/{o}.o" for o in objects), "-o", f"{work}/{name}"], check=True)
                print(subprocess.run([f"{work}/{name}"], check=True, timeout=90, capture_output=True, text=True).stdout.splitlines()[-1])

    def test_pace(self):
        """A picture is looked for when it is due: how often a processor is woken, and how late it is noticed."""
        with tempfile.TemporaryDirectory() as work:
            subprocess.run(["clang++", "-std=c++17", "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-Wall", "-Wextra", "-Werror",
                            str(ROOT / "tests/video/pace.cpp"), "-o", f"{work}/pace"], check=True)
            print(subprocess.run([f"{work}/pace"], check=True, timeout=60, capture_output=True, text=True).stdout.strip())

    def test_rooms(self):
        """Films that come and go find room and never share any."""
        with tempfile.TemporaryDirectory() as work:
            subprocess.run(["clang++", "-std=c++17", "-O2", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-Wall", "-Wextra", "-Werror",
                            str(ROOT / "tests/video/rooms.cpp"), "-o", f"{work}/rooms"], check=True)
            print(subprocess.run([f"{work}/rooms"], check=True, timeout=60, capture_output=True, text=True).stdout.strip())

    def test_copies(self):
        """Pictures copied by several threads arrive whole."""
        with tempfile.TemporaryDirectory() as work:
            flags = ["-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror"]
            running = [subprocess.Popen(["clang++", *flags, *kind, str(ROOT / "tests/video/copy.cpp"), "-o", f"{work}/{i}"])
                       for i, kind in enumerate((["-fsanitize=address,undefined", "-fno-sanitize-recover=all"], ["-fsanitize=thread"]))]
            self.assertEqual([r.wait() for r in running], [0, 0])
            for i in range(2):
                said = subprocess.run([f"{work}/{i}"], check=True, timeout=60, capture_output=True, text=True).stdout.strip()
            print(said)

    def test_held(self):
        """Surfaces that come round again are kept, none is lost, and there is a limit for all programs."""
        with tempfile.TemporaryDirectory() as work:
            subprocess.run(["clang++", "-std=c++17", "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-Wall", "-Wextra", "-Werror",
                            str(ROOT / "tests/video/held.cpp"), "-o", f"{work}/held"], check=True)
            print(subprocess.run([f"{work}/held"], check=True, timeout=60, capture_output=True, text=True).stdout.strip())

    def test_sizes(self):
        """The helper program takes the banners of Apple's pages, up to 8192 x 4352, and leaves what is tiny to the CPU (sizes.mm); and when the unit fails,
        every picture goes back to its program once (failed.mm)."""
        with tempfile.TemporaryDirectory() as work:
            shutil.copyfile(UPSTREAM / "native-video/X1EVideoParavirtAbi.h", Path(work) / "X1EVideoParavirtAbi.h")
            work = f"{work}/daemon"
            Path(work).mkdir()
            patched(work, "drivers/video/helper/patches", UPSTREAM / "native-video/daemon")
            libraries = [w for name in ("Foundation", "IOKit", "CoreMedia", "CoreVideo", "VideoToolbox") for w in ("-framework", name)]
            running = [subprocess.Popen(["clang++", "-std=c++20", "-fobjc-arc", "-w", *more, "-I", work, str(ROOT / f"tests/video/{name}.mm"), *libraries, "-o", f"{work}/{name}"])
                       for name, more in (("sizes", []), ("failed", ["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]))]
            self.assertEqual([r.wait() for r in running], [0, 0])
            for name in ("sizes", "failed"):
                r = subprocess.run([f"{work}/{name}"], timeout=60, capture_output=True, text=True)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr[-2000:])
                print(r.stdout.strip())
            text = (Path(work) / "x1e_vt_encoderd.mm").read_text()
            self.assertIn("gDecSessions.size() >= x1e_vt_dec::kMaxDecSessions", text)
        rooms = code("drivers/video/VideoRoom.h")
        self.assertIn("most = 16,", rooms)

    def test_one_codec(self):
        """This chip has one codec: nothing knows a clock, a switch or a register of the second one (videocc-glymur.c, gcc-glymur.c)."""
        text = code("drivers/video/VideoPower.h") + code("drivers/video/VideoStart.h") + code("drivers/video/VideoEngine.h")
        for word in ("0x80a4", "0x80b8", "0x80c8", "0x80d8", "0x8118", "0x32044", "0x40070", "kVcc", "kGcc", "0x87700000", "0x1947"):
            self.assertNotIn(word, text)

    def test_first_right_then_there(self):
        """No program finds the unit before its films were right, and a start that broke off here is followed by one without it."""
        text = code("drivers/video/SurfaceVideo.cpp")
        begin = text[text.index("::begin()"):text.index("void SurfaceVideo::run()")]
        order = [begin.index(w) for w in ("Trail::wait()", "DataFile::whole(", "b.open(", "trail.may()", "trail.step(", "apiSelfTest()", "trail.good()")]
        self.assertEqual(order, sorted(order))
        run = text[text.index("void SurfaceVideo::run()"):]
        self.assertLess(run.index("if (why) return;"), run.index("x1e_vtpv::publish()"))
        self.assertEqual(text.count("publish()"), 1)

    def test_patches(self):
        """Ours fit upstream's files to the letter; and of Safari's processes only the one with the entitlement gets in."""
        for folder, files in (("drivers/video/patches", UPSTREAM / "native-video"), ("drivers/video/helper/patches", UPSTREAM / "native-video/daemon")):
            with tempfile.TemporaryDirectory() as work:
                patched(work, folder, files)
                if "helper" not in folder:
                    text = (Path(work) / "X1EVideoParavirt.h").read_text()
                    door = text[text.index("IOReturn newUserClient("):]
                    self.assertLess(door.index("surface9::mayWatch(owningTask)"), door.index("OSTypeAlloc(AppleVideoToolboxParavirtualizationUserClient)"))
        may = code("drivers/video/SurfaceVideo.cpp")
        may = may[may.index("static bool mayWatch("):may.index("} // namespace") if "} // namespace" in may else may.index('#include "X1EVideoParavirt.h"')]
        self.assertIn("if (strncmp(name, granted, 16)) return true;", may)
        self.assertIn("has == kOSBooleanTrue", may)

    def test_stack(self):
        """A kernel thread has 16 KiB: the image's table is no local variable, and no client's call reads a file."""
        start, driver = code("drivers/video/VideoStart.h"), code("drivers/video/SurfaceVideo.cpp")
        self.assertEqual(start.count("QcomMdtImage image"), 1)
        self.assertLess(start.index("QcomMdtImage image"), start.index("unsigned reach()"))
        self.assertEqual(driver.count("DataFile"), 2)           # its header, and reading it once
        self.assertNotIn("DataFile", code("drivers/video/VideoEngine.h") + start)

    def test_secure_world(self):
        """The calls that the kernel may make: the five images of the machine, and the video unit's three parts, word for word."""
        board = code("platform/HardBoard.h")
        self.assertIn("what >> 8 == 2 && (a == 1 || a == 36 || a == 9 || a == 18 || a == 37)", board)
        self.assertIn("if (!image && !parts) return {-1, 0, 0, 0};", board)
        self.assertEqual(board.count("smc #0"), 1)

    def test_installation(self):
        """The script on a folder of its own instead of the system's: brings three files, notices a broken one, and takes them away."""
        with tempfile.TemporaryDirectory() as work:
            work = Path(work)
            folder, system = work / "video", work / "system"
            folder.mkdir()
            shutil.copyfile("/usr/bin/true", folder / "x1e-vt-encoderd")
            (folder / "x1e-vt-encoderd").chmod(0o755)
            subprocess.run(["codesign", "-f", "-s", "-", folder / "x1e-vt-encoderd"], check=True, capture_output=True)
            good, old = work / "good.mbn", work / "old.mbn"
            good.write_bytes(b"\x7fELF\1vfw-3.6:x\0BUILD_DATE=Aug 31 2026\0" + bytes(5000))
            old.write_bytes(b"\x7fELF\1video-firmware.3.6-x\0BUILD_DATE=Jan  5 2026\0")
            with self.assertRaisesRegex(ValueError, "one codec"):
                video.prepare(folder, old)
            self.assertEqual(video.prepare(folder, good), {"firmware": "Aug 31 2026", "files": 3})
            text = (folder / "video.sh").read_text()
            for a, b in (("/private/var/db", f"{system}/db"), ("/usr/local/libexec", f"{system}/libexec"), ("/Library/LaunchDaemons", f"{system}/jobs"),
                         ('"$(id -u)" = 0', "0 = 0"), ("chown root:wheel", "true"), ("launchctl bootout", "true bootout")):
                self.assertIn(a, text)
                text = text.replace(a, b)
            (folder / "video.sh").write_text(text)

            def run(*args):
                r = subprocess.run(["sh", folder / "video.sh", *args], capture_output=True, text=True)
                return r.returncode, r.stdout + r.stderr
            self.assertEqual(run()[0], 0)
            self.assertFalse(system.exists())
            code_, said = run("--install")
            self.assertEqual((code_, "PASS" in said), (0, True), said)
            self.assertEqual((system / "db/surface-2076/qcvss8480.mbn").read_bytes(), good.read_bytes())
            self.assertEqual(sorted(p.name for p in system.rglob("*") if p.is_file()), ["org.surfacedarwin.video.plist", "qcvss8480.mbn", "x1e-vt-encoderd"])
            self.assertEqual(run("--install")[1].count("the same already"), 3)
            (folder / "qcvss8480.mbn").write_bytes(b"x")
            code_, said = run("--install")
            self.assertEqual((code_, "did not arrive whole" in said), (1, True))
            self.assertEqual((system / "db/surface-2076/qcvss8480.mbn").read_bytes(), good.read_bytes())
            self.assertEqual(run("--remove")[0], 0)
            self.assertFalse([p for p in system.rglob("*") if p.is_file()])


if __name__ == "__main__":
    unittest.main()
