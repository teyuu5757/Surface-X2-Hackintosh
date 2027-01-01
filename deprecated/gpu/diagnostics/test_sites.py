# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "diagnostics"))
import sites_report

A = "2026-12-28 10:00:00 WindowServer SurfaceMetal rc4 sites seq=%d part=%d events=%d lost=%d%s"


class Sites(unittest.TestCase):
    def test_latest_complete_report(self):
        text = "\n".join((
            A % (1, 0, 3, 0, " 3ok0=2 0La12=1"),
            "unrelated line",
            A % (2, 0, 40, 1, " 0La12=9 1Dr7=5 2nt2=4"),
            A % (2, 1, 40, 1, " 3ok0=20 4np12=2 4ix0=1 4al0=1"),
            A % (3, 1, 50, 1, " 3ok0=30"),          # part 0 of report 3 was lost
        ))
        got = sites_report.latest(text)["rc4"]
        self.assertEqual((got["seq"], got["events"], got["lost"], len(got["rows"])), (2, 40, 1, 7))
        self.assertIn((0, "La", 12, 9), got["rows"])
        out = sites_report.render(got)
        self.assertIn("first refusal of a command: 9", out)
        self.assertIn("     5  100.0%  Dr line 7", out)
        self.assertIn("not tried: an earlier pass cut the history", out)
        self.assertIn("commands with 12 passes or uploads", out)
        self.assertIn("first replayed pass at position 0", out)
        self.assertEqual(sites_report.latest("nothing"), {})

    def test_states_and_calls(self):
        text = "\n".join((
            A % (4, 0, 30, 0, " 5st1=6 5ea2=4 5fw1=3 6be2=2 6en2=1 6fw0=1 3ok0=9"),
            "WindowServer SurfaceMetal rc4 calls seq=3 lost=0 setDepthBias:slopeScale:clamp:=9+0",
            "WindowServer SurfaceMetal rc4 calls seq=4 lost=1 setDepthBias:slopeScale:clamp:=3+0 setViewports:count:=0+1",
        ))
        got = sites_report.latest(text)["rc4"]
        self.assertEqual(got["calls"], [("setDepthBias:slopeScale:clamp:", 3, 0), ("setViewports:count:", 0, 1)])
        out = sites_report.render(got)
        for want in ("kept in the queue for the original encoder: 13", "cull mode other than none", "attachments: size",
                     "original encoder opened during encoding: 4", "command turned mixed while encoding: render pass",
                     "a selector with a pointer argument (see calls)", "selectors passed on", "1 not counted",
                     "     3 + 0      setDepthBias:slopeScale:clamp:", "     0 + 1      setViewports:count:"):
            self.assertIn(want, out)

    def test_source_lines(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "SurfaceLayer.h").write_text(
                "one\n    if (!usable(target,true,level,slice) || wide) return stop();\n"
                "    if (!batch.setup(pass)) {\n        return stop();\n")
            (Path(d) / "build.py").write_text("x\n")
            self.assertEqual(sites_report.describe("La", 2, d),
                             "SurfaceLayer.h:2  if (!usable(target,true,level,slice) || wide) return stop();")
            self.assertEqual(sites_report.describe("La", 4, d), "SurfaceLayer.h:4  if (!batch.setup(pass)) { return stop();")
            self.assertEqual(sites_report.describe("La", 9, d), "La line 9")
            self.assertEqual(sites_report.describe("Dr", 1, d), "Dr line 1")
            self.assertEqual(sites_report.describe("bu", 1, d), "build.py:1  x")

    def test_refused(self):
        for bad in ("\n".join((A % (1, 0, 3, 0, " 0La1=1"), A % (1, 0, 3, 0, " 0La1=1"))),
                    "\n".join((A % (1, 0, 3, 0, " 0La1=1"), A % (1, 1, 4, 0, " 0La2=1"))),
                    "\n".join((A % (1, 0, 3, 0, " 0La1=1"), A % (1, 1, 3, 0, " 0La1=2")))):
            with self.assertRaises(ValueError):
                sites_report.latest(bad)
        self.assertEqual(sites_report.latest(A % (1, 0, 3, 0, " 0La1=1") + "\nApp " + A.split(" ", 3)[3] % (1, 0, 9, 0, " 0La1=5"),
                                             process="WindowServer")["rc4"]["events"], 3)


if __name__ == "__main__":
    unittest.main()
