# SPDX-License-Identifier: MIT
"""USB4: the start and the stop of both routers on a model of the chip, the programs' way out of the Windows driver, and the trial program."""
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
sys.path.insert(0, str(ROOT / "drivers/usb4"))
import firmware  # noqa: E402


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

    def test_program(self):
        """The trial program builds, asks what is plugged in before it touches anything, and writes each step down before it is taken."""
        with tempfile.TemporaryDirectory() as work:
            subprocess.run(["sh", str(ROOT / "diagnostics/lab/build.sh"), f"{work}/usb4", "usb4"], check=True, env={"PATH": "/usr/bin:/bin", "TMPDIR": work})
            self.assertEqual(subprocess.run([f"{work}/usb4"], capture_output=True).returncode, 2)
        text = code("diagnostics/lab/usb4.cpp")
        begin = text[text.index("static int attempt("):text.index("int main(")]
        order = [begin.index(w) for w in ("plugged(index)", "number()", 'open("usb4-trail.txt"', "signal(s, SIG_IGN)", "r.start(", "ask(h)", "r.stop()")]
        self.assertEqual(order, sorted(order))
        self.assertIn("fcntl(trail, F_FULLFSYNC)", text)
        self.assertNotRegex(text, r"printf\([^;]*serial")                       # the chip's number stays where it is

    def test_two_ports(self):
        """No connector leads to the third router: nothing knows its places (UBF0.PRT2, URS2, gcc_usb4_2_*)."""
        text = "".join(code(f"drivers/usb4/{f}") for f in ("Usb4Ports.h", "Usb4Phy.h", "Usb4Router.h")) + code("diagnostics/lab/usb4.cpp")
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
