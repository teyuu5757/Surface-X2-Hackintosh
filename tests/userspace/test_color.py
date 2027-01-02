# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The colour profile of the built-in panel (installer/panel_profile.py, userspace/color)."""
import importlib.util
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FILE = ROOT / "userspace/color/SurfacePro13OLED.icc"
spec = importlib.util.spec_from_file_location("panel_profile", ROOT / "installer/panel_profile.py")
make = importlib.util.module_from_spec(spec)
spec.loader.exec_module(make)


def tags(data):
    count, = struct.unpack_from(">I", data, 128)
    return {name: data[at:at + size] for name, at, size in (struct.unpack_from(">4sII", data, 132 + 12 * i) for i in range(count))}


class Color(unittest.TestCase):
    def test_same(self):
        """The file is what the program makes, to the last byte."""
        self.assertEqual(make.profile(), FILE.read_bytes())

    def test_measurements(self):
        """Taken back to the measured white, the profile has the measured colours and greys."""
        found = tags(FILE.read_bytes())
        number = lambda tag, n: [v / 65536 for v in struct.unpack_from(f">{n}i", found[tag], 8)]
        chad = number(b"chad", 9)
        back = make.inverse((tuple(chad[:3]), tuple(chad[3:6]), tuple(chad[6:])))
        colours = [number(tag, 3) for tag in (b"rXYZ", b"gXYZ", b"bXYZ")]
        self.assertEqual(tuple(round(sum(c[k] for c in colours) * 65536) for k in range(3)), make.D50)      # so a grey is a grey
        for colour, measured in [*zip(colours, make.PRIMARIES), ([v / 65536 for v in make.D50], make.WHITE)]:
            light = make.times(back, colour)
            for k in range(2):
                self.assertAlmostEqual(light[k] / sum(light), measured[k] / sum(measured), delta=0.0003)
        self.assertEqual(found[b"rTRC"], found[b"gTRC"])
        self.assertEqual(found[b"rTRC"], found[b"bTRC"])
        kind, power = struct.unpack(">4s8xi", found[b"rTRC"])
        self.assertEqual(kind, b"para")
        self.assertTrue(2.21 < power / 65536 < 2.24)
        black, white = make.BLACK[1], make.WHITE[1]
        for level, (_, light, _) in make.GREYS.items():
            if level > 7:
                self.assertAlmostEqual(((level / 255) ** (power / 65536) * (white - black) + black) / light, 1, delta=0.025, msg=level)

    def test_nobodys(self):
        """No maker, model or number of a device, our own rights, and nothing of Microsoft's or of this Mac."""
        data = FILE.read_bytes()
        self.assertEqual((data[48:64], data[80:100]), (bytes(16), bytes(20)))
        for word in ("Microsoft", "/Users/", "SDC"):
            self.assertNotIn(word.encode(), data)
            self.assertNotIn(word.encode("utf-16-be"), data)
        self.assertIn(make.RIGHTS.encode("utf-16-be"), tags(data)[b"cprt"])

    def test_the_system_takes_it(self):
        code = r"""#include <ColorSync/ColorSync.h>
#include <stdio.h>
int main(int c, char **v) {
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)v[c - 1], (CFIndex)strlen(v[c - 1]), false);
    ColorSyncProfileRef p = ColorSyncProfileCreateWithURL(url, NULL); char name[64] = "";
    if (!p || !ColorSyncProfileVerify(p, NULL, NULL)) return 1;
    CFStringRef s = ColorSyncProfileCopyDescriptionString(p); CFStringGetCString(s, name, sizeof name, kCFStringEncodingUTF8); printf("%s", name); return 0; }"""
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(["clang", "-x", "c", "-", "-o", f"{tmp}/take", "-framework", "ColorSync", "-framework", "CoreFoundation"], input=code, text=True, check=True)
            self.assertEqual(subprocess.run([f"{tmp}/take", FILE], check=True, capture_output=True, text=True).stdout, make.NAME)


if __name__ == "__main__":
    unittest.main()
