# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""turnip_report.py on lines made from the kernel's own formats (drivers/gpu/GpuDriver.h) and on a log as SurfaceTurnip.app writes it."""
import contextlib
import io
from pathlib import Path
import re
import runpy
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
REPORT = runpy.run_path(str(ROOT / "diagnostics/turnip_report.py"), run_name="report")
DRIVER = (ROOT / "drivers/gpu/GpuDriver.h").read_text()


def kernel_format(start):
    """The format of the journal line that begins so, as the driver has it: the literals of one call, joined."""
    at = DRIVER.index('journal.line("' + start)
    literals = re.match(r'journal\.line\(((?:"(?:[^"\\]|\\.)*"\s*)+)', DRIVER[at:])[1]
    text = "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', literals)).replace("\\n", "\n")
    return re.sub(r"%(?:ll)?([ux])", lambda m: "%" + ("d" if m[1] == "u" else "x"), text)


STEP = kernel_format("M7 turnip step=")
OTHER = kernel_format("M7 other ")
BEAT = kernel_format("M7 turnip rounds=")
CORE = kernel_format("M7 turnip core ").replace("%.*s", "%s")
SAID = kernel_format("M7 turnip says ")
CHECK = kernel_format("M7 turnip check=")
LOST = kernel_format("M7 turnip lost ")
LEFT = kernel_format("M7 turnip left ")


def step(step, value=0, at=9000, route=2, now=None, status=0, detail=0, read=0):
    now = step if now is None else now
    return STEP % (step, value, at, route, now, status, detail, read, 4, 2, 48, 0, 0x1000080012000, 2356, 132, 107, 0x1234567890, 4, 0, 10, 10, 0, 0,
                   26, 1, 1, 1 << 16 | 0x8f00, 6, 0)


class TurnipReport(unittest.TestCase):
    def test_formats_are_the_kernels(self):
        self.assertEqual(STEP.count("%"), 29)
        self.assertEqual(OTHER, "M7 other wanted=%d\n")

    def test_journal(self):
        read = lambda text: REPORT["journal"](b"\0\0junk before\n" + text.encode() + b"\0" * 64)
        asked = OTHER % 2
        self.assertEqual(read("M7 step=1 stage=1\nM7 other wanted=0 read=2 used=0\n")["verdict"], "nothing of a start of the GPU is recorded")
        self.assertEqual(read("")["verdict"], "nothing of a start of the GPU is recorded")
        self.assertIn("nothing of its steps", read(asked)["verdict"])
        # A reset: the last step begun is the journal's last line.
        cut = read(asked + "".join(step(n, at=9000 + n) for n in range(1, 7)))
        self.assertEqual(cut["begun"], ["tables", "microcode", "hardware", "attach", "ring", "engine"])
        self.assertIn("during the step 'engine'", cut["verdict"])
        self.assertEqual(cut["asked"], dict(mode="plain"))
        self.assertEqual(cut["unset"], dict(early=26, late=1, left=1, pipe=1, register="0x8f00", read="0x6"))
        self.assertEqual(read("M7 other wanted=2 read=0 used=0\n")["asked"], dict(mode="plain", note_error=0, used_error=0))
        # A start that is refused says where.
        failed = read(asked + step(1) + step(2) + step(3) + step(0, value=0xe00002ca, now=3, status=0xe00002ca, detail=2, read=0x1127))
        self.assertEqual(failed["verdict"], "the start failed in the step 'hardware' with 0xe00002ca (detail 0x2, read 0x1127)")
        # One that runs: looks at the core, what it says, and the end.
        steps = "".join(step(n, at=9000 + n) for n in range(1, 14)) + step(0, at=9100, now=13)
        beat = step(13, value=4000, at=19100) + BEAT % (4000, 1, 0) + CORE % "wired 12 MiB of 9216, surfaces 0" + CORE % "clocks: paired 1 times"
        ran = read(asked + steps + beat + SAID % ("page fault 1 at 0x7123456000: metal-conformance[412]", 0))
        self.assertEqual((ran["verdict"], ran["started_ms"], len(ran["beats"]), ran["beats"][0]["faults"]), ("started, and ran to the end of the journal", 9100, 1, 1))
        self.assertEqual(ran["begun"][-1], "running")
        # 27.3-0.0.18: the checks of the rings, and what they led to. A start that ends in one says in which.
        checks = CHECK % (2, 0, 0x22222222, 0x22222222, 0xff123456, 0) + CHECK % (3, 0, 0, 0, 0, 384)
        seen = read(asked + steps + checks + LOST % (0x18e07, 0, 0x40) + LEFT % (2356, 0, 3, 1, 1, 1, 0, 0, 1, 0x6b3054, 1, 1, 0x301000, 0, 0xc0000000))
        self.assertEqual([(row["check"], row["fill"], row["wrong"]) for row in seen["checks"]], [(2, 0x22222222, 0), (3, 0, 384)])
        self.assertEqual(seen["lost"], [(0x18e07, 0, 0x40)])
        self.assertEqual(seen["left"], {"list": 2356, "blind": 0, "differs": 3, "lost": 1, "alone": 1, "loses": 1, "lock": [0, 0, 1, 0x6b3054],
                                         "privilege": 1, "level": 1, "kept": [0x301000, 0, 0xc0000000]})
        # As 27.3-0.0.19 to 27.3-0.2.4 wrote it.
        self.assertEqual(read(asked + steps + "M7 turnip left list=2356 blind=0 differs=0 lost=41 alone=1 loses=1 lock=0,0,0,6b3054\n")["left"]["lock"], [0, 0, 0, 0x6b3054])
        self.assertEqual(read(asked.replace("=2", "=3") + kernel_format("M7 rings why=") % (0, ord("s"), 0, 0, 0, 9000))["asked"], dict(mode="ring"))
        desk = read(asked + steps + kernel_format("M7 turnip desk ") % (900, 4100, 16000, 0, 900, 950, 2100, 9000, 0, 2))["desk"]
        self.assertEqual((desk[0]["frames"], desk[0]["wait"], desk[0]["waitpeak"], desk[0]["empty"]), (900, 2100, 9000, 2))
        other = read(asked + steps + kernel_format("M7 turnip other ") % (12, 3, 1, 2868 << 16 | 1792, 0x42475241, 6 << 16 | 128))["other"]
        self.assertEqual(other, [dict(centred=12, scaled=3, refused=1, size=0xb340700, format=0x42475241, told=0x60080)])
        # As 27.3-1.1.7 wrote it first, all in one line; as it was in 27.3-1.1.8; and as it is now.
        listed = lambda *n: ",".join(map(str, n))
        old = "M7 turnip ease wish=75 why=4 row=4 beat=8352 need=603 wait=2000 downs=3 alarms=1 steps=9 ms=51000 ruled=%s eased=%s\n" % (listed(*range(1, 9)), listed(*range(9, 17)))
        ease = read(asked + steps + old)["ease"]
        self.assertEqual((ease[0]["wish"], ease[0]["ms"], ease[0]["ruled"], ease[0]["eased"]), (75, 51000, list(range(1, 9)), list(range(9, 17))))
        second = "M7 turnip ease wish=90 why=4 row=4 beat=8352 need=67 wait=2000 downs=3 alarms=1 steps=9 ms=51000 cost=2 gives=71 late=33 long=1\n"
        for kind in range(3):
            second += "M7 turnip pictures kind=%d took=%s ends=%s\n" % (kind, listed(*range(kind, kind + 8)), listed(*range(kind + 8, kind + 16)))
        ease = read(asked + steps + second + "M7 turnip would need=70 downs=2 alarms=1 ms=%s\n" % listed(*range(9)))["ease"]
        self.assertEqual((len(ease), ease[0]["cost"], ease[0]["shared"], ease[0]["endseased"], ease[0]["would"]["ms"]), (1, 2, list(range(2, 10)), list(range(9, 17)), list(range(9))))
        new = kernel_format("M7 turnip need ") % (100, 6, 3, 3, 8352, 50, 3, 9, 1, 4, 2, 51000, 180, 950)
        for kind in range(4):
            new += kernel_format("M7 turnip pictures ") % (kind, *range(kind, kind + 16))
        need = read(asked + steps + new)["ease"]
        self.assertEqual((len(need), need[0]["base"], need[0]["lowms"], need[0]["votemost"], need[0]["low"], need[0]["endslowshared"]), (1, 3, 51000, 950, list(range(1, 9)), list(range(11, 19))))
        with tempfile.TemporaryDirectory() as directory, contextlib.redirect_stdout(io.StringIO()) as said:
            path = Path(directory) / "surface-gpu.log"
            path.write_text(asked + steps + second + new)
            REPORT["main"]([str(path)])
        # A GPU that switches itself off: the text is GpuOff.h's.
        words = (ROOT / "drivers/gpu/GpuOff.h").read_text()
        words = "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', words[words.index("return snprintf(text,room,"):].split(";")[0])).replace("%u", "%d")
        lines = kernel_format("M7 turnip off note=") .replace("%c", "%s") % ("?", 300, 0, 0, 1, 7000)
        lines += kernel_format("M7 turnip off %s") % (words % (2, 0, 300, 900, 400, 60000, 41000, 12, 3, 140, 1, 0, 0, 0, 0, 0, 0, 390, 39000, 180, 0, 0, 0, 0, 0, 900, 800, 7000, 60, 50, 17, 2, 0, 0, 0, 0, 3, 30000, 5, 100, 250, 20, 10, 4, 0, 1, 2, 2, 9000, 0, 0, 0, 10, 0x10140), 70000)
        lines += kernel_format("M7 turnip off %s") % (words % (3, 7, 0, 900, 400, 60000, 41000, 12, 3, 140, 1, 2, 0x80000e01, 1, 0x10062, 5, 0, 390, 39000, 180, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0x80000001, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 300, 3, 3, 0, 0), 80000)
        lines += kernel_format("M7 turnip off %s") % (words % (2, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 90000, 21000, 38000, 0x10c, 0, 0, 0, 0, 0, 0, 0, 0x30, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0), 90000)
        lines += kernel_format("M7 turnip off unlike") % (3, 1, " 1:9e64 2>0 0:ae10 4000000>0")
        off = read(asked + lines)["off"]
        self.assertEqual((off[0]["note"], off[1]["entries"], off[1]["wakemost"], off[2]["refusedat"], off[2]["at"]), ("?", 400, 180, 0x80000e01, 80000))
        with tempfile.TemporaryDirectory() as directory, contextlib.redirect_stdout(io.StringIO()) as told:
            path = Path(directory) / "surface-gpu.log"
            path.write_text(asked + steps + lines)
            REPORT["main"]([str(path)])
        for what in ("it begins, after 300 us", "41000 of 60000 ms; 390 jobs found it off and waited 100 us each, 180 at the most", "given up for this start, for somebody came", "2 ACCESSES WITHOUT A VOTE, the last a write of e01",
                     "in use, taken down as a whole while the display is dark", "taken down 4 times, 90000 ms in all; 21000 us for the way down and 38000 us for the way up", "it went wrong there: 10c", "10 page faults while it may go off, the last at 10140", "it had to be started anew, with 300 us; at that moment it was off (3, 3)", "not as before at comparison 3: 9e64 of pipe 1 was 2, is 0, ae10 was 4000000, is 0", "waits for the trial of the interrupt (four minutes on the first start of a version), a pause",
                     "a vote of the thread 900, of the interrupt 800, the fence 7000, a change of rings 60, not of the part that goes off 50",
                     "compared 17 times, 2 times not as before; 3 times a job came into it; 2 of them right after the display had been dark",
                     "off for 30000 ms in all (from their ends and beginnings); waits of jobs: 5 under 150 us, 100 under 200 us, 250 under 250 us, 20 under 300 us, 10 under 500 us, 4 under 1000 us, 1 of 2000 us and more; "
                     "before 2 of those of 500 us and more its firmware had been told something since the last job",
                     "the first 62 of pipe 1: 5, now 0; of those compared, number 2, 32, 63"):
            self.assertIn(what, told.getvalue())
        self.assertIn("lost a step for it", said.getvalue())
        self.assertIn("pictures at a lower one beside programs", said.getvalue())
        self.assertIn("950 at the most", said.getvalue())
        flip = read(asked + steps + kernel_format("M7 turnip show open=") % (2, 0, 0x9c000000, 33000) +
                    kernel_format("M7 turnip flip ") % (2, 1000, 998, 2500, 40, 120000, 9000, 700, 1, 2, 300, 0, 0, 0, 0))
        self.assertEqual((flip["show"], flip["flip"][0]["shown"], flip["flip"][0]["copy"]), (dict(open=2, code=0, base=0x9c000000, at=33000), 998, 2500))
        clock = read(asked + steps + kernel_format("M7 turnip clock level=") % (9, 9, 9, 8, 455, 612, 40, 0, 12000, 1, 2, 3, 4, 5, 6, 7, 8, 9000, 12000, 850, 0x80000001, 3, 1) +
                     (kernel_format("M7 turnip long n=") % (1, 41000000, 93000, "Safari[852] for 90 ms, 2 on the rings, 1 in the line")))
        self.assertEqual((clock["clock"][0]["gate"], clock["clock"][0]["full"]), (0x80000001, 850))
        self.assertEqual((clock["clock"][0]["ms"][8], clock["clock"][0]["heat"], clock["clock"][0]["mode"]), (9000, 455, 1))
        self.assertEqual(clock["long"], [dict(n=1, at=41000000, us=93000, who="Safari[852] for 90 ms, 2 on the rings, 1 in the line")])
        waited = read(asked + steps + kernel_format("M7 stall n=") % (3, 41000000, 4, 0, 52000, 17) +
                      kernel_format("M7 ladder why=") % (0, ord("+"), 8, 9, 9, 3, 0, 9000))
        self.assertEqual(waited["waits"], [dict(n=3, at=41000000, us=52000, what="the panel")])
        self.assertEqual(waited["marks"], ["ladder why=0 adaptive=43 proven=8 trying=9 ceiling=9 level=3 error=0 at=9000"])
        # The interrupt at the end of a job: the last word about it, and how late the ends were noticed without it and with it.
        said = kernel_format("M7 line why=")
        late = kernel_format("M7 late how=")
        heard = read(asked + steps + said % (0, ord("s"), 0, 1, 1, 0, 0, 0xa003, 10, 9, 1, 0, 0, 0, 30000) + said % (1, ord("r"), 0, 2, 2, 0, 0, 0xa003, 900, 700, 210, 1, 0, 0, 41000) +
                     late % (1, 200, 700, 4100, 10, 30, 60, 60, 30, 8, 2) + late % (2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0))
        self.assertEqual((heard["line"]["heed"], heard["line"]["read"], heard["late"][0]["in"], heard["late"][0]["most"]), (2, 0xa003, [10, 30, 60, 60, 30, 8, 2], 4100))
        words = list(REPORT["interrupt"](heard["line"], heard["late"]))
        self.assertEqual(len(words), 2)
        self.assertIn("relied on; its note says relied on, not proven yet after 0 bad ends; called 900 times, 700 for ends, 210 for switches, 1 for nothing", words[0])
        self.assertIn("noticed by looking after 700 us, 4100 at most, of 200; under 0.05 ms: 5 %, under 0.2 ms: 20 %, under 0.5 ms: 50 %, under 1 ms: 80 %", words[1])
        given = read(asked + steps + said % (6, ord("-"), 0, 3, 0, 3, 0, 0xa003, 64, 0, 0, 64, 0, 0, 41000))
        self.assertIn("not used; its note says not to be used", next(REPORT["interrupt"](given["line"], given["late"])))
        self.assertIn("given up: it was raised without end (code 0, read a003)", next(REPORT["interrupt"](given["line"], given["late"])))
        self.assertIsNone(read(asked + steps)["line"])
        # As 27.3-0.0.18 wrote it.
        older = read(asked + steps + checks + "M7 turnip left saves=1 list=2356 changed=41 at=ae6b from=80 to=0\n")
        self.assertEqual(older["left"], {"saves": 1, "list": 2356, "changed": 41, "at": 0xae6b, "from": 0x80, "to": 0})
        self.assertIn("check 3 (ring 1, behind the first switch)", read(asked + step(10) + step(15, value=3))["verdict"])
        self.assertEqual((ran["core"][0], ran["said"][0]), ("wired 12 MiB of 9216, surfaces 0", "page fault 1 at 0x7123456000: metal-conformance[412] (0 more unrecorded)"))
        for end, why in ((1, "went to sleep"), (2, "rings failed"), (3, "reported a fault"), (9, "does not know (9)")):
            self.assertIn(why, read(asked + steps + step(14, value=end, at=60000))["verdict"])
        for bad in (asked + step(17), asked + CHECK % (11, 0, 0, 0, 0, 0), asked + "M7 turnip something=1\n", asked + step(1).replace("now=1", "now=99")):
            with self.assertRaises(ValueError, msg=bad):
                read(bad)

    def test_log(self):
        text = """== SurfaceTurnip 27.3-0.0.16 at 2026-12-30: accelerator found, the route answers 0xe00002d8, driver bundle present
== asked for route 2: 0
== SurfaceTurnip 27.3-0.0.16 at 2026-12-30: accelerator found, the route answers 0, driver bundle present
== metal-conformance --driver /System/Library/Caches/TurnipMetal.bundle
PASS copy.buffers                         0.2 s  
FAIL metal4.drawables                     1.5 s  no drawable for frame 0
PASS depth.formats                        0.2 s  
1 passed, 1 failed
== metal-conformance ended: exit 1
== metal-bench --driver /System/Library/Caches/TurnipMetal.bundle submits
device Adreno (TM) X2-85
clock                                                            0.57 ms         0.51       0.66   n 8
submit back to back, total                                      92.25 us        82.42     119.00   n 3000
== metal-bench ended: exit 0
== end: 2 passed, 1 failed, 9 lines
== SurfaceTurnip 27.3-0.0.16 at 2026-12-30: accelerator found, the route answers 0, driver bundle present
== metal-conformance --driver /System/Library/Caches/TurnipMetal.bundle
PASS copy.buffers                         0.2 s  
"""
        first, second, third = REPORT["log"](text)
        self.assertEqual((first["asked"], first["passed"], first["complete"]), ("asked for route 2: 0", [], False))
        self.assertEqual(([name for name, _, _ in second["passed"]], second["failed"]), (["copy.buffers", "depth.formats"], [("metal4.drawables", 1.5, "no drawable for frame 0")]))
        self.assertEqual((second["ended"], second["complete"]), ({"metal-conformance": ("exit", 1), "metal-bench": ("exit", 0)}, True))
        self.assertEqual(second["bench"]["submit back to back, total"], dict(median=92.25, unit="us", low=82.42, high=119.0, samples=3000))
        self.assertEqual(REPORT["groups"](second["failed"]), {"metal4": 1})
        # A reset during the run: what was on the disk counts, and the run is not complete.
        self.assertEqual((len(third["passed"]), third["complete"]), (1, False))


if __name__ == "__main__":
    unittest.main()
