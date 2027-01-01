# SPDX-License-Identifier: MIT
"""USB4: the start and the stop of both routers and all that the driver does on a model of the machine, the programs' way out of the Windows driver,
and that the driver does nothing before it is asked."""
from hashlib import sha256
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
UPSTREAM = ROOT / "third_party/snapdragon-hackintosh/stage1-kc/native-usb4"
sys.path[:0] = [str(ROOT / "drivers/usb4"), str(ROOT / "tests/storage")]
import firmware  # noqa: E402
import real_lines  # noqa: E402


def code(path):
    return re.sub(r"//[^\n]*", "", (ROOT / path).read_text())


class Usb4(unittest.TestCase):
    def test_model(self):
        """32 starts and stops, and 14 faults for each port: each is named, and USB 3 has its port back as it was."""
        with tempfile.TemporaryDirectory() as work:
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", str(ROOT / "tests/usb4/router.cpp"), "-o", f"{work}/router"], check=True)
            done = subprocess.run([f"{work}/router"], capture_output=True, text=True, timeout=60)
            self.assertEqual((done.returncode, done.stdout), (0, "usb4: 32 starts and stops, 28 faults, both ports\n"), done.stderr)

    def test_upstream(self):
        """The parts of Guoguang's driver that are used here as they are: the ring, the packets and the description of a router."""
        with tempfile.TemporaryDirectory() as work:
            subprocess.run(["clang++", "-std=c++17", "-O1", "-fsanitize=address,undefined", str(UPSTREAM / "test_usb4_r1.cpp"), "-o", f"{work}/r1"], check=True)
            self.assertIn("PASS", subprocess.run([f"{work}/r1"], check=True, capture_output=True, text=True, timeout=60).stdout)

    def test_trial(self):
        """Looking writes nothing; a port is given back whether the router answers or not; and every refusal comes before the first write."""
        with tempfile.TemporaryDirectory() as work:
            flags = ["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
            for name in ("QcomSmem", "QcomGlink"):
                subprocess.run(["clang", "-std=c11", *flags, "-c", str(UPSTREAM.parent / f"native-display/{name}.c"), "-o", f"{work}/{name}.o"], check=True)
            subprocess.run(["clang++", "-std=c++17", *flags, "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", str(ROOT / "tests/usb4/trial.cpp"), f"{work}/QcomSmem.o", f"{work}/QcomGlink.o",
                            "-o", f"{work}/trial"], check=True)
            done = subprocess.run([f"{work}/trial"], capture_output=True, text=True, timeout=60)
            self.assertEqual((done.returncode, done.stdout), (0, "usb4 trial: looks, 4 tries, 12 refusals, 14 failures\n"), done.stderr)

    def test_link(self):
        """A device at the other end, Thunderbolt 3 and USB4, both ways round: it says what it is, nothing is written that it does not have, and the
        port is USB 3's again whatever happened."""
        with tempfile.TemporaryDirectory() as work:
            flags = ["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
            for name in ("QcomSmem", "QcomGlink"):
                subprocess.run(["clang", "-std=c11", *flags, "-c", str(UPSTREAM.parent / f"native-display/{name}.c"), "-o", f"{work}/{name}.o"], check=True)
            subprocess.run(["clang++", "-std=c++17", *flags, "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", str(ROOT / "tests/usb4/link.cpp"), f"{work}/QcomSmem.o", f"{work}/QcomGlink.o",
                            "-o", f"{work}/link"], check=True)
            done = subprocess.run([f"{work}/link"], capture_output=True, text=True, timeout=120)
            self.assertEqual((done.returncode, done.stdout), (0, "usb4 link: 76 devices, 64 failures, 48 refusals\n"), done.stderr)

    def test_pcie(self):
        """The root port of a tunnel and the disk behind it, in cases of several kinds: found by the numbers and windows alone, and nothing is touched once the
        cable has gone."""
        with tempfile.TemporaryDirectory() as work:
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", str(ROOT / "tests/usb4/pcie.cpp"), "-o", f"{work}/pcie"], check=True)
            done = subprocess.run([f"{work}/pcie"], capture_output=True, text=True, timeout=60)
            self.assertEqual((done.returncode, done.stdout), (0, "usb4 pcie: 16 disks, 142 failures\n"), done.stderr)

    def test_turn(self):
        """A plug that is turned over: USB 3 on the other pair of lanes."""
        with tempfile.TemporaryDirectory() as work:
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", str(ROOT / "tests/usb4/turn.cpp"), "-o", f"{work}/turn"], check=True)
            done = subprocess.run([f"{work}/turn"], capture_output=True, text=True, timeout=60)
            self.assertEqual((done.returncode, done.stdout), (0, "usb4 turn: both ways round, what a reset takes comes back, a side that does not start is left\n"), done.stderr)

    def test_plug(self):
        """What is plugged in, from the processor that knows it; and its own messages only when root has asked for them."""
        with tempfile.TemporaryDirectory() as work:
            flags = ["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
            subprocess.run(["clang", "-std=c11", *flags, "-c", str(UPSTREAM.parent / "native-display/QcomGlink.c"), "-o", f"{work}/glink.o"], check=True)
            subprocess.run(["clang++", "-std=c++17", *flags, "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", str(ROOT / "tests/usb4/plug.cpp"), f"{work}/glink.o",
                            "-o", f"{work}/plug"], check=True)
            done = subprocess.run([f"{work}/plug"], capture_output=True, text=True, timeout=60)
            self.assertEqual((done.returncode, done.stdout), (0, "usb4 plug: two versions, two connectors, one dock, two silences, one unknown\n"), done.stderr)

    def test_by_itself(self):
        """What the driver does without being asked: from the internal disk alone it follows the plugs and takes disks behind cables, each with a word on the
        disk before every step, and not again after a start that stopped in one. All else is for root."""
        text = code("drivers/usb4/SurfaceUSB4.cpp")
        start = text[text.index("bool start(IOService *provider) override"):text.index("void run()")]
        self.assertLess(start.index("sysctl_register_oid("), start.index("if (follows())"))
        self.assertIn("if (cableWanted() && served.begin())", start)
        self.assertIn("return v && follows();", text)
        self.assertIn('return plugs && PE_parse_boot_argn("surface-disk-root", &disk, sizeof(disk)) && disk == 1;', text)
        keep = text[text.index("void keep()"):text.index("static bool mayFollow()")]
        order = [keep.index(w) for w in ("trial->talking", "!programmed(k)", "board->trail.may()", "keeper->begin()", "keeper->due(", "serveCable(", "board->trail.good()", "keeper->ended(")]
        self.assertEqual(order, sorted(order))
        # Not while the look at the plugs has its own step on the disk (27.3-0.9.52 took that for a start that had stopped).
        self.assertLess(keep.index("!__atomic_load_n(&working, __ATOMIC_ACQUIRE)"), keep.index("!programmed(k)"))
        may = start[start.index("static bool mayFollow()"):]
        order = [may.index(w) for w in ("Trail::wait()", "uptimeMs() < early", "trail.may()", "trail.step(")]
        self.assertEqual(order, sorted(order))
        run = text[text.index("void run()"):]
        order = [run.index(w) for w in ("!mayFollow()", "once(wanted)", "Trail{plugNote}.good()", "plugged_.poll()")]
        self.assertEqual(order, sorted(order))
        self.assertIn("wanted = Follow;", start)
        self.assertNotIn("CTLFLAG_ANYBODY", text)
        once = text[text.index("const char *once("):text.index("int usb4Switch(")]
        order = [once.rindex(w) for w in ("trail.may()", "programmed(k)", "trial->attempt(", "trail.good()")]
        self.assertEqual(order, sorted(order))
        # What root asks for only reads. The system's own disk is looked at twice before the system has it.
        self.assertEqual(re.findall(r"withReader\(port, ([^,]+),", text), ["false", "__atomic_load_n(&writing"])
        serve = text[text.index("Keeper::Outcome serveCable("):text.index("const char *once(")]
        self.assertLess(serve.index("__atomic_store_n(&renew, 0u"), serve.index("&writing"))
        order = [serve.index(w) for w in ("256, true, false)", "256, true, true)", "served.run(")]
        self.assertEqual(order, sorted(order))
        trial = code("drivers/usb4/Usb4Trial.h")
        begin = trial[trial.index("bool attempt("):trial.index("private:")]
        self.assertLess(begin.index("plugged(i)"), begin.index("runs(i,"))
        runs = trial[trial.index("bool runs("):]
        order = [runs.index(w) for w in ("number(false)", "b.memory(", "take(i)", "r.start(", "converse(i, work)", "r.stop()", "leave(i)")]
        self.assertEqual(order, sorted(order))
        # The chip's: taken, looked at, given to the start. A display's: from its description to the system. Never said.
        self.assertEqual(re.findall(r"serial", trial), ["serial"] * 5)
        for said in re.findall(r"b\.say\((.*?)\);", trial, re.S):
            self.assertNotIn("serial", said)
        self.assertNotIn("IOInterrupt", text + trial)

    def test_serve(self):
        """The disk behind a cable as the system has it: several threads, and a cable that goes at any moment. And what is tried again, and when no more."""
        with tempfile.TemporaryDirectory() as work:
            real_lines.ours(work)
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", "-I", work, str(ROOT / "tests/usb4/serve.cpp"), "-o", f"{work}/serve"], check=True)
            done = subprocess.run([f"{work}/serve"], capture_output=True, text=True, timeout=120)
            self.assertEqual((done.returncode, done.stdout), (0, "usb4 serve: 24 plugs, every request answered once, and what does not work is left alone until it is pulled\n"), done.stderr)

    def test_screen(self):
        """A display says what it is, in both ports, without a touch of the picture's link; and it gets the desktop: every clock has its source for as long as it
        runs, the link is never told to be idle, all is as before afterwards, and its serial number stays unsaid."""
        with tempfile.TemporaryDirectory() as work:
            flags = ["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
            for name in ("QcomSmem", "QcomGlink"):
                subprocess.run(["clang", "-std=c11", *flags, "-c", str(UPSTREAM.parent / f"native-display/{name}.c"), "-o", f"{work}/{name}.o"], check=True)
            subprocess.run(["clang++", "-std=c++17", *flags, "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-Wno-unused-function",
                            str(ROOT / "tests/usb4/screen.cpp"), f"{work}/QcomSmem.o", f"{work}/QcomGlink.o",
                            "-o", f"{work}/screen"], check=True)
            done = subprocess.run([f"{work}/screen"], capture_output=True, text=True, timeout=120)
            self.assertEqual((done.returncode, done.stdout), (0, "usb4 screen: 6 displays, 16 refusals, 10 failures; 44 desktops, 28 of them lost or never there\n"), done.stderr)

    def test_same_places(self):
        """The windows of the hardware layer are those of the table."""
        board = (ROOT / "platform/HardBoard.h").read_text()
        for at in ("0x15600000, 0x100000", "0x15800000, 0x100000", "0x00fd4000, 0x14000", "0x088f0000, 0x4000", "0x01fd5000, 0xc000", "0x0a600000, 0x10000", "0x0a800000, 0x10000", "0x0af00000, 0x20000",
                   "0x0af54000, 0x1c000"):
            self.assertIn("{" + at + ",", board)
        names = re.search(r"enum Place : unsigned \{(.*?)Places \};", board, re.S)[1].replace("\n", " ").split(",")
        windows = re.findall(r"^        \{0x[0-9a-f]+, 0x[0-9a-f]+, \w+\},", board, re.M)
        self.assertEqual(len([n for n in names if n.strip()]), len(windows))

    def test_in_the_collection(self):
        """The build knows every file of the driver."""
        build = (ROOT / "kernel/collection.py").read_text()
        for f in (ROOT / "drivers/usb4").glob("*.h"):
            self.assertIn(f.name, build)
        self.assertIn('"SurfaceUSB4": "drivers/usb4/SurfaceUSB4.cpp"', build)
        used = set(re.findall(r'native-usb4/(\w+\.h)"', "".join((ROOT / "drivers/usb4" / n).read_text() for n in ("Usb4Router.h", "Usb4Trial.h", "Usb4Link.h"))))
        while True:
            more = used | {n for f in used for n in re.findall(r'#include "(X1EUsb4\w+\.h)"', (UPSTREAM / f).read_text())}
            if more == used:
                break
            used = more
        for name in used:
            self.assertIn(name, build)

    def test_two_ports(self):
        """No connector leads to the third router: nothing knows its places (UBF0.PRT2, URS2, gcc_usb4_2_*)."""
        text = "".join(code(f"drivers/usb4/{f}") for f in ("Usb4Ports.h", "Usb4Phy.h", "Usb4Router.h", "Usb4Link.h", "Usb4Trial.h", "SurfaceUSB4.cpp"))
        for word in ("0x15700000", "0x1573f000", "0x088e1000", "0x0a000000", "0xe0004", "0xe0008", "0x600c4", "0xbe000"):
            self.assertNotIn(word, text)

    def test_same_programs(self):
        """The tool takes the programs that the router accepts."""
        text = (ROOT / "drivers/usb4/Usb4Ports.h").read_text()
        for name, (size, digest) in firmware.PROGRAMS.items():
            bytes_ = ", ".join(f"0x{b:02x}" for b in bytes.fromhex(digest))
            self.assertIn(bytes_, re.sub(r",\s+", ", ", text))
            self.assertIn(f", {size},", text)

    def test_find(self):
        """Only whole pieces with the right sum, wherever they are in the driver."""
        def program(seed, first, second):
            words = [(seed * (i + 1) * 2654435761) & 0xFFFFFFFF for i in range(first + second)]
            return struct.pack(f"<II{first}I", 0, first, *words[:first]) + struct.pack(f"<II{second}I", first * 4 + 32, second, *words[first:])
        one, two = program(3, 200, 50), program(7, 90, 120)
        known = {"a": (len(one), sha256(one).hexdigest()), "b": (len(two), sha256(two).hexdigest())}
        filler = b"\0" * 64 + bytes(range(1, 253))
        driver = b"MZ\0\0" + filler + one + filler + two + b"\0" * 12
        self.assertEqual(firmware.find(driver, known), {"a": one, "b": two})
        at = driver.index(two) + 40
        self.assertEqual(firmware.find(driver[:at] + b"\1\2\3\4" + driver[at + 4:], known), {"a": one})
        self.assertEqual(firmware.find(driver[:-13], known), {"a": one})
        self.assertEqual(firmware.find(b"MZ", known), {})
        for bad in (one[:-4], struct.pack("<II", 0, 0), struct.pack("<III", 2, 1, 5), struct.pack("<IIIII", 0, 1, 5, 0, 1) + b"\0" * 4, struct.pack("<II", 0, 1 << 30)):
            self.assertFalse(firmware.whole(bad, 0, len(bad)), bad[:12])
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work) / "out"
            firmware.save(folder, {"a": one})
            self.assertEqual(((folder / "a").read_bytes(), (folder / "a").stat().st_mode & 0o777), (one, 0o600))
            (folder / "b").symlink_to(folder / "a")
            with self.assertRaises(ValueError):
                firmware.save(folder, {"b": two})
            self.assertEqual((folder / "a").read_bytes(), one)
            bad = Path(work) / "driver.sys"
            bad.write_bytes(driver)
            done = subprocess.run([sys.executable, str(ROOT / "drivers/usb4/firmware.py"), str(bad), f"{work}/none"], capture_output=True, text=True)
            self.assertEqual((done.returncode, Path(f"{work}/none").exists()), (1, False))


if __name__ == "__main__":
    unittest.main()
