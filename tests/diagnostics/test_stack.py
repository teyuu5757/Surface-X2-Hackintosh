# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "diagnostics"))
import stack_check

PAC, RET, BL = 0xD503237F, 0xD65F0FFF, 0x94000010
PUSH16, PUSH96, PUSH144D = 0xA9BF7BFD, 0xA9BA6FFC, 0x6DB723E9   # stp ..., [sp, #-n]!
SUB432, SUB4096, SUBX9 = 0xD106C3FF, 0xD14007FF, 0xCB2963FF     # sub sp, sp, ...


def collection(drivers):
    """A file set with one text section for each driver: name -> words."""
    names = sorted(drivers)
    sizes = [32 + ((len(n) + 8) & ~7) for n in names]
    at = (32 + sum(sizes) + 4095) & ~4095
    head, body = b"", b""
    for name, size in zip(names, sizes):
        words = drivers[name]
        code = at + len(body) + 32 + 72 + 80
        inner = struct.pack("<IiiIIIII", 0xFEEDFACF, 0x100000C, 2, 11, 1, 152, 0, 0)
        inner += struct.pack("<II16sQQQQiiII", 0x19, 152, b"__TEXT_EXEC", 0x1000 + code, len(words) * 4, code, len(words) * 4, 5, 5, 1, 0)
        inner += struct.pack("<16s16sQQIIIIIIII", b"__text", b"__TEXT_EXEC", 0x1000 + code, len(words) * 4, code, 2, 0, 0, 0x80000400, 0, 0, 0)
        inner += struct.pack("<%dI" % len(words), *words)
        head += struct.pack("<IIQQII", 0x80000035, size, 0x1000 + at + len(body), at + len(body), 32, 0)
        head += name.encode().ljust(size - 32, b"\0")
        body += inner + b"\0" * (-len(inner) % 8)
    top = struct.pack("<IiiIIIII", 0xFEEDFACF, 0x100000C, 2, 12, len(names), len(head), 0, 0)
    return (top + head).ljust(at, b"\0") + body


class StackFrames(unittest.TestCase):
    def run_check(self, drivers, limits):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "kc"
            path.write_bytes(collection(drivers))
            return stack_check.check(path, limits)

    def test_frames(self):
        words = [PAC, PUSH16, RET,
                 PAC, PUSH96, PUSH16, SUB432, BL, SUB4096, RET,      # nothing counts after the first call
                 PAC, PUSH144D, PUSH16, SUB4096, SUB432, RET]
        report = self.run_check({"a.one": words, "b.two": [PAC, SUB432, RET]}, {"a.one": 4688, "b.two": 432})
        self.assertTrue(report["pass"])
        self.assertEqual(report["drivers"], {"a.one": dict(functions=3, largest=4688, limit=4688),
                                              "b.two": dict(functions=1, largest=432, limit=432)})
        report = self.run_check({"a.one": words, "b.two": [PAC, SUB432, RET]}, {"a.one": 543, "b.two": 431})
        self.assertFalse(report["pass"])
        self.assertEqual([(r[0], r[2]) for r in report["over"]], [("a.one", 4688), ("a.one", 544), ("b.two", 432)])
        # Drivers that are not listed are not measured.
        self.assertTrue(self.run_check({"a.one": words, "b.two": [PAC, SUB4096, RET]}, {"a.one": 4688})["pass"])

    def test_refused(self):
        report = self.run_check({"a.one": [PAC, PUSH16, SUBX9, RET]}, {"a.one": 1 << 20})
        self.assertFalse(report["pass"])
        self.assertEqual(len(report["unknown"]), 1)
        with self.assertRaises(ValueError):
            self.run_check({"a.one": [PAC, RET]}, {"a.one": 64, "c.none": 64})
        with self.assertRaises(ValueError):
            self.run_check({"a.one": [RET, RET]}, {"a.one": 64})
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "kc"
            path.write_bytes(b"\0" * 64)
            with self.assertRaises(ValueError):
                stack_check.check(path, {"a.one": 64})

    def test_limits(self):
        self.assertEqual(set(stack_check.LIMITS), {"org.surfacedarwin.driver.SurfaceDisplay", "com.x1e.driver.CpuMetal",
                                                   "org.surfacedarwin.driver.SurfaceHost",
                                                   *("org.surfacedarwin.driver.Surface" + n for n in
                                                      ("SAM", "Platform", "Bluetooth", "Touch", "Buttons", "Radio", "CPU", "NVMe", "Off", "Journal", "Audio", "Camera", "Video", "Npu", "USB4"))})
        self.assertLessEqual(max(v for k, v in stack_check.LIMITS.items() if not k.endswith(("Touch", "Audio"))), 1280)


if __name__ == "__main__":
    unittest.main()
