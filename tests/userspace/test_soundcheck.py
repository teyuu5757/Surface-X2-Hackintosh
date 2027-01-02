# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-1.2.0. From a measurement to the speakers' sound and back: userspace/soundcheck against speakers and a room that are made up, and the scripts of the session against a Surface that is."""
import importlib.util
import os
from pathlib import Path
import random
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "userspace/soundcheck"
spec = importlib.util.spec_from_file_location("fit", HERE / "fit.py")
fit = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fit)


class Measurement(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.at = Path(cls.tmp.name)
        for source, name in ((ROOT / "tests/userspace/soundcheck_model.c", "model"), (ROOT / "tests/audio/test_voice.c", "voice")):
            subprocess.run(["clang", "-O2", "-Wall", "-Wextra", "-Werror", source, "-o", cls.at / name], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_(self, *args, **more):
        return subprocess.run([str(a) for a in args], capture_output=True, text=True, timeout=120, **more)

    def test_loop(self):
        """Speakers without low tones, too much at 3 kHz, a narrow hole, and the right one turned: measured, worked out, at work, and measured again."""
        first, second, values = (self.at / n for n in ("first.txt", "second.txt", "values.txt"))
        done = self.run_(self.at / "model", "reversed")
        self.assertIn("ONE IS REVERSED", done.stdout)
        first.write_text(done.stdout)
        done = self.run_(sys.executable, "-I", HERE / "fit.py", first, "--out", values)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("the right side is turned back", done.stdout)
        numbers = [int(x) for x in values.read_text().split()]
        self.assertEqual(numbers[:4], [1, 15, 1, -1])
        rows = numbers[11:]
        hz = [100, 130, 200, 300, 1500, 3200, 900, 2200]
        made = fit.response([(rows[i + 1], rows[i + 2] / 10, rows[i + 3] / 1000, rows[i + 4] / 100) for i in range(0, len(rows), 5)], fit.turns(hz))
        self.assertLess(max(made[:2]), 0.1)
        self.assertGreater(min(made[2:4]), 2)               # more low tones
        self.assertLess(made[5], made[3] - 4)               # less of what is too much
        self.assertLess(made[4], max(made[6:]) + 1.5)        # and the hole of 14 dB stays a hole
        second.write_text(self.run_(self.at / "model", "short", "reversed", "values", *numbers[2:]).stdout)
        done = self.run_(sys.executable, "-I", HERE / "fit.py", "--check", first, second, values)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertIn("polarity now: THE TWO MOVE ALIKE", done.stdout)
        # What is heard is level up to 1 kHz and falls by 1 dB an octave from there, within 2 dB, where the limits let it and no hole is; it was nearly 5 dB off and more.
        self.assertGreater(min(self.off(first)), 4)
        self.assertLess(max(self.off(second)), 2)
        # Without the values at work, the check says so.
        second.write_text(self.run_(self.at / "model", "short", "reversed").stdout)
        self.assertEqual(self.run_(sys.executable, "-I", HERE / "fit.py", "--check", first, second, values).returncode, 1)
        # A measurement that lost something, or is no whole one, gives no values.
        whole = first.read_text()
        silent = re.sub(r"^(band right \S+) .*$", r"\1 -150.0 -150.0 -3.0", whole, flags=re.M)
        weak = re.sub(r"^(band left \S+) (\S+) (\S+) (\S+)$", lambda m: f"{m[1]} {float(m[2]) - 12:.2f} {float(m[3]) - 12:.2f} {m[4]}", whole, flags=re.M)
        cut = whole[:whole.index("TONES")] + "check done\n"
        for text in (cut, whole.replace("both 0, right 0", "both 480, right 480"), silent, weak, whole[:2000], "NOT DONE: the sound is off\n"):
            self.assertNotIn(text, (whole, ""))
            first.write_text(text)
            self.assertNotEqual(self.run_(sys.executable, "-I", HERE / "fit.py", first).returncode, 0)

    def off(self, path):
        for rows in fit.read(path)[0].values():
            hz = [x[0] for x in rows]
            heard = fit.smooth(hz, [(x[1] + x[2]) / 2 for x in rows], [1] * len(hz), 0.5)
            apart = [v + max(0, fit.math.log2(f / 1000)) for f, v in zip(hz, heard) if 350 <= f <= 5000 and not 1150 < f < 2000]
            middle = sum(apart) / len(apart)
            yield max(abs(v - middle) for v in apart)

    def test_refuse(self):
        """The Mac and the sound plug-in refuse the same."""
        rnd = random.Random(7)
        seen = set()
        for _ in range(150):
            rows = []
            for _ in range(rnd.randrange(4)):
                kind = rnd.randrange(1, 5)
                rows += [rnd.randrange(1, 4), kind, rnd.choice([1000, 1500, 2500, 3000, 20000, 90000]), rnd.choice([500, 707, 1000, 1400]), 0 if kind == 4 else rnd.randrange(-900, 601)]
            numbers = [1, rnd.choice([1, 1, -1]), 0, rnd.choice([0, -200]), 500, 800, 700, rnd.choice([0, -150]), len(rows) // 5] + rows
            if rnd.random() < 0.1:
                numbers[rnd.randrange(9)] += 2000
            if numbers[8] > 16:
                numbers[8] = 17
            ours = fit.refuse(numbers)
            self.assertEqual(int(self.run_(self.at / "voice", "refuse", *numbers, *[0] * 5).stdout), ours, numbers)
            seen.add(ours)
        self.assertEqual(seen, {0, 1, 2, 3})


FAKE = {
    "sudo": '#!/bin/bash\n[ "$1" = -n ] && shift\nexec "$@"\n',
    "chown": "#!/bin/bash\nexit 0\n", "sync": "#!/bin/bash\nexit 0\n", "tccutil": "#!/bin/bash\nexit 0\n", "caffeinate": "#!/bin/bash\nexec sleep 30\n", "ioreg": "#!/bin/bash\nexit 0\n",
    "pkill": "#!/bin/bash\nexit 0\n",
    # The driver and the plug-in in a folder: values, parts, serial, taken.
    "sysctl": '''#!/bin/bash
S="$FAKE_STATE"; cd "$S"
[ "$1" = -n ] && shift
case $1 in
debug.surface_voice_values=*) [ -e refuse ] && { echo "sysctl: Invalid argument" >&2; exit 1; }; v=${1#*=}; echo "$v" > values; echo "$v" | cut -d' ' -f2 > parts; echo $(($(cat serial) + 1)) > serial;;
debug.surface_voice=*) echo "${1#*=}" > parts; echo "${1#*=}" >> turns;;
debug.surface_voice_values) s=$(cat serial); t=$(cat taken); w=0; [ -e wrong ] && w=3
    [ "$s" = 0 ] && v= || v="1 $(cat parts) $(cut -d' ' -f3- values)"; echo "v=1 serial=$s taken=$t why=$w refused=0 file=0 second=0 set=$v";;
debug.surface_voice_factory=*) [ -e refuse ] && exit 1; v=${1#*=}; echo "${v:24:8}" | sed 's/\\(..\\)\\(..\\)\\(..\\)\\(..\\)/\\4\\3\\2\\1/' > sum; echo $(($(cat mserial) + 1)) > mserial;;
debug.surface_voice_factory) w=0; [ -e wrong ] && w=5; echo "v=1 serial=$(cat mserial) taken=$(cat mtaken) why=$w refused=0 file=$(cat mfile) bytes=648 sum=$(cat sum)";;
debug.surface_voice) cat parts;;
esac
''',
    # Clicks: B, A, B, and what is liked.
    "open": '''#!/bin/bash
while [ $# -gt 0 ]; do [ "$1" = --stdout ] && out=$2; [ "$1" = --stderr ] && : > "$2"; shift; done
echo A > "$out"; for x in B A B; do sleep 0.3; echo $x >> "$out"; done; sleep 0.3; echo "like $(cat "$FAKE_STATE/likes")" >> "$out"
''',
}


class Session(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.at = Path(self.tmp.name)
        self.state, tools, self.folder = self.at / "state", self.at / "tools", self.at / "session"
        for d in (self.state, tools, self.folder, self.at / "db"):
            d.mkdir()
        for name, text in {**FAKE, "zeros": None}.items():
            if text:
                (tools / name).write_text(text)
                (tools / name).chmod(0o755)
        for name, text in (("serial", "0"), ("taken", "0"), ("parts", "0"), ("values", ""), ("mserial", "0"), ("mtaken", "0"), ("mfile", "0"), ("sum", "00000000")):
            (self.state / name).write_text(text + "\n")
        self.kept = self.at / "db/voice.txt"
        shutil.copy(HERE / "sound.sh", self.folder)
        text = (HERE / "voice.sh").read_text()
        self.assertIn("file=/private/var/db/surface-2076/voice.txt\n", text)
        (self.folder / "voice.sh").write_text(text.replace("/private/var/db/surface-2076/voice.txt", str(self.kept)))
        zeros = self.folder / "zeros"
        zeros.write_text('#!/bin/bash\n[ -e "$FAKE_STATE/wrong" ] || { cp "$FAKE_STATE/serial" "$FAKE_STATE/taken"; cp "$FAKE_STATE/mserial" "$FAKE_STATE/mtaken"; }\n')
        zeros.chmod(0o755)
        reader = self.folder / "factory/surface-factory-sound"                  # the maker's values, made up
        reader.parent.mkdir()
        reader.write_text('#!/bin/bash\n[ "$1" = read ] && [ ! -e "$FAKE_STATE/nowindows" ] || { echo "STOP" >&2; exit 1; }\nprintf "SFSOUND2aaaaWXYZbbbbbbbb" > "$2"\n')
        reader.chmod(0o755)
        self.maker = self.at / "db/factory.dat"
        self.line = "1 15 1 1 0 0 500 800 700 -120 1 3 2 30000 1000 -300"
        (self.folder / "values.txt").write_text(self.line + "\n")
        self.env = {**os.environ, "PATH": f"{tools}:{os.environ['PATH']}", "FAKE_STATE": str(self.state)}

    def tearDown(self):
        self.tmp.cleanup()

    def do(self, script, *args):
        return subprocess.run(["bash", self.folder / script, *args], capture_output=True, text=True, env=self.env, timeout=60)

    def parts(self):
        return (self.state / "parts").read_text().strip()

    def test_values(self):
        self.assertNotEqual(self.do("voice.sh", "keep").returncode, 0)         # nothing there yet
        done = self.do("voice.sh", "set")
        self.assertEqual((done.returncode, self.parts()), (0, "15"), done.stdout + done.stderr)
        self.assertIn("after a start: the old sound", done.stdout)
        self.assertEqual((self.do("voice.sh", "old").returncode, self.parts()), (0, "0"))
        self.assertNotEqual(self.do("voice.sh", "keep").returncode, 0)         # the old sound is not kept as a new one
        self.assertFalse(self.kept.exists())
        self.assertEqual((self.do("voice.sh", "new").returncode, self.parts()), (0, "15"))
        done = self.do("voice.sh", "keep")
        self.assertEqual((done.returncode, self.kept.read_text()), (0, self.line + "\n"), done.stdout + done.stderr)
        self.assertEqual(stat.S_IMODE(self.kept.stat().st_mode), 0o644)
        self.assertEqual((self.do("voice.sh", "forget").returncode, self.kept.exists(), self.parts()), (0, False, "0"))

    def test_refused(self):
        (self.state / "refuse").touch()
        self.assertEqual((self.do("voice.sh", "set").returncode, self.parts()), (1, "0"))
        (self.state / "refuse").unlink()
        (self.state / "wrong").touch()                                         # the plug-in does not take them
        self.assertEqual((self.do("voice.sh", "set").returncode, self.parts()), (1, "0"))
        self.assertNotEqual(self.do("voice.sh", "keep").returncode, 0)
        self.assertNotEqual(self.do("sound.sh", "listen").returncode, 0)

    def test_maker(self):
        """The maker's sound: read, switched on, compared, kept, forgotten; and nothing of it without values that the plug-in has taken."""
        (self.state / "nowindows").touch()
        self.assertEqual((self.do("voice.sh", "read").returncode, (self.folder / "factory.dat").exists()), (1, False))
        (self.state / "nowindows").unlink()
        self.assertNotEqual(self.do("sound.sh", "compare").returncode, 0)
        self.assertEqual((self.do("voice.sh", "factory").returncode, self.parts()), (1, "0"))
        (self.state / "wrong").touch()
        self.assertEqual((self.do("voice.sh", "read").returncode, self.do("voice.sh", "factory").returncode, self.parts()), (1, 1, "0"))
        (self.state / "wrong").unlink()
        done = self.do("voice.sh", "read")
        self.assertEqual((done.returncode, self.parts()), (0, "0"), done.stdout + done.stderr)     # there, and not on
        self.assertNotIn("SFSOUND", done.stdout)
        said = set()
        for now in ("0", "15"):
            if now == "15":
                self.do("voice.sh", "set")
            for likes in ("A", "B"):
                (self.state / "likes").write_text(likes)
                (self.state / "turns").write_text("")
                done = self.do("sound.sh", "compare")
                turns = (self.state / "turns").read_text().split()
                self.assertEqual((done.returncode, self.parts()), (0, now), done.stdout + done.stderr)
                a, b = turns[0], turns[1]
                self.assertEqual((sorted((a, b)), turns), (sorted(("36", str(int(now) | 64))), [a, b, a, b, now]))
                word = "factory" if (a if likes == "A" else b) == "36" else "now"
                self.assertIn(f"liked: {word} ", done.stdout)
                said.add(word)
        self.assertLessEqual(said, {"now", "factory"})
        self.assertEqual((self.do("voice.sh", "factory").returncode, self.parts()), (0, "36"))
        self.assertNotEqual(self.do("sound.sh", "compare").returncode, 0)
        # That choice is the control center's to remember, and the values stay where install.sh has put them.
        self.maker.touch()
        self.assertEqual((self.do("voice.sh", "keep").returncode, self.kept.exists()), (1, False))
        self.assertEqual((self.do("voice.sh", "forget").returncode, self.maker.exists(), self.parts()), (0, True, "0"))

    def test_listen(self):
        self.do("voice.sh", "set")
        self.do("voice.sh", "old")
        said = set()
        for likes in ("A", "B", "same", "none"):
            (self.state / "likes").write_text(likes)
            (self.state / "turns").write_text("")
            done = self.do("sound.sh", "listen")
            turns = (self.state / "turns").read_text().split()
            self.assertEqual((done.returncode, self.parts()), (0, "0"), done.stdout + done.stderr)      # as it was before
            a, b = turns[0], turns[1]
            self.assertEqual((sorted((a, b)), turns), (["15", "16"], [a, b, a, b, "0"]))
            word = {"same": "same", "none": "nothing"}.get(likes) or {"16": "old", "15": "new"}[a if likes == "A" else b]
            self.assertIn(f"liked: {word} ", done.stdout)
            said.add(word)
        self.assertLessEqual({"same", "nothing"}, said)


if __name__ == "__main__":
    unittest.main()
