#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The maker's tuning of the speakers: the processing (drivers/audio/hal/FactorySound.h) and the reader (drivers/audio/factory). Every value here is made up, and so are the files that the reader gets."""
import importlib.util
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FLAGS = ["-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined"]
HZ = [40 + 7 * i * i + 60 * i for i in range(20)]
CURVE = [[(7 * i) % 33 - 16 for i in range(20)], [(5 * i) % 29 - 14 for i in range(20)]]
LIMIT = [-170, -138, -90] + [0] * 17
GROUPS = ["5,-200,12288,7,70,24", "12,-104,8192,9,90,-8", "20,0,32768,11,110,0", "1,2,3"]
NAME = "QCASD_DEV_0FCD_SUBSYS_MSHW{}_REV_{}_AUCD_SUBSYS_MSHW0123.xml"
DEVICE = "QCASD\\VEN_QCOM&DEV_0FCD&SUBSYS_MSHW{}&REV_{}"
VALUES = "<8sII8sII20f20f20f20ff48fI24f"


def section(*lines, end="SUCCESS"):
    return ">>>  [Setup online Device Install (Hardware initiated) - X]\n" + "".join(f"     dvi:      {line}\n" for line in lines) + f"<<<  Section end 2026/01/02 03:04:05.678\n<<<  [Exit status: {end}]\n\n"


def configured(machine):
    return "{Configure Device - " + DEVICE.format(*machine.split("-")) + "&0\\6&1234&0&0} 03:04:05.006"


def words(numbers):
    return ",".join(map(str, numbers))


def tuning(date="01/02/2026 03:04:05", curve=CURVE, limit=f'value="{words(LIMIT)}"', filters='<filter speaker="1" enabled="1" type="1" f0="900" gain="-2.500000" q="1.500000"/>', kind="music", peq=1, eq=1, boost=40, squeeze=0, count=3, agc=0, groups=GROUPS, head=""):
    return f"""<?xml version="1.0" encoding="utf-8"?>{head}
<device_data><tuning_date value="{date}"/>
<constant><band_20_freq fs_44100="{words(HZ)}" fs_48000="{words(HZ)}"/><nothing target="{words([0] * 20)}"/></constant>
<endpoint type="headphone" operating_mode="normal" fs="48000"><profile type="{kind}"/></endpoint>
<endpoint type="internal_speaker" operating_mode="normal" fs="48000"><profile type="movie"/><profile type="{kind}">
<tuning-cp><volmax-boost value="{boost}"/></tuning-cp><tuning-vlldp>
<audio-optimizer-enable value="{eq}"/><audio-optimizer-bands><ch_00 value="{words(curve[0])}"/><ch_01 value="{words(curve[1])}"/></audio-optimizer-bands>
<regulator-tuning><threshold_high {limit}/></regulator-tuning>
<mb-compressor-enable value="{squeeze}"/><mb-compressor-agc-enable value="{agc}"/><mb-compressor-tuning><group_count value="{count}"/>{"".join(f'<band_group_{i} value="{g}"/>' for i, g in enumerate(groups))}</mb-compressor-tuning><speaker-peq-enable value="{peq}"/><speaker-peq-filters>{filters}<filter speaker="0" enabled="0" type="2" f0="100" q="1"/></speaker-peq-filters>
</tuning-vlldp></profile></endpoint></device_data>"""


class Factory(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        spec = importlib.util.spec_from_file_location("factory_build", ROOT / "drivers/audio/factory/build.py")
        build = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(build)
        cls.tool = build.main(Path(cls.folder.name) / "tool")

    def setUp(self):
        self.windows = Path(tempfile.mkdtemp(dir=self.folder.name)) / "Windows"
        self.out = self.windows.parent / "values"
        self.log(section(configured("0123-0a")))

    def log(self, text, name="setupapi.setup.log"):
        (self.windows / "INF").mkdir(parents=True, exist_ok=True)
        (self.windows / "INF" / name).write_bytes(text if isinstance(text, bytes) else text.replace("\n", "\r\n").encode())

    def put(self, text, machine="0123-0A", package="dax3_ext_qc.inf_arm64_0011", name=NAME):
        place = self.windows / "System32/DriverStore/FileRepository" / package
        place.mkdir(parents=True, exist_ok=True)
        (place / name.format(*machine.split("-"))).write_text(text)
        return place

    def run_it(self, *words):
        return subprocess.run([self.tool, *map(str, words)], capture_output=True, text=True)

    def read(self):
        got = self.run_it("read", self.out, self.windows)
        if got.returncode:
            self.assertFalse(self.out.exists(), "half a tuning is none")
            return got.stderr
        return struct.unpack(VALUES, self.out.read_bytes())

    def test_sound(self):
        tool = Path(self.folder.name) / "test"
        subprocess.run(["clang", "-O2", *FLAGS, Path(__file__).with_name("test_factory.c"), "-o", tool], check=True)
        done = subprocess.run([tool], capture_output=True, text=True)
        self.assertEqual((done.returncode, done.stdout.splitlines()[-1:]), (0, ["PASS"]), done.stdout + done.stderr[-2000:])

    def test_values(self):
        """What is in the file arrives, in Hz and dB; the unit of the bands is a sixteenth of a dB, and the filters are in dB already."""
        self.put(tuning())
        v = self.read()
        self.assertEqual((v[0], v[1], v[3], v[4:6]), (b"SFSOUND2", self.out.stat().st_size, b"0123-0A\0", (0, 1)))
        self.assertEqual(list(v[6:26]), HZ)
        self.assertEqual([list(v[26:46]), list(v[46:66])], [[x / 16 for x in side] for side in CURVE])
        self.assertEqual(list(v[66:86]), [x / 16 for x in LIMIT])
        self.assertEqual(v[86], 2.5)
        self.assertEqual(v[87 + 24:87 + 27], (900, -2.5, 1.5))
        self.assertEqual((v[87:87 + 24], v[87 + 27:]), ((0,) * 24, (0,) * 46))
        shown = self.run_it("show", self.out)
        self.assertEqual(shown.returncode, 0)
        self.assertIn("0123-0A, 0 and 1 filters, 0 groups in the compressor, 3 bands with a limit", shown.stdout)
        self.out.write_bytes(self.out.read_bytes()[:-1] + b"\1")
        self.assertIn("not whole", self.run_it("show", self.out).stderr)

    def test_compressor(self):
        """Its groups: where they end in Hz and not at all for the last, dB, a part of one, and milliseconds. What is beyond the count is not looked at."""
        self.put(tuning(squeeze=1))
        v = self.read()
        self.assertEqual(v[135], 3)
        self.assertEqual(v[136:], (HZ[5], -12.5, 0.375, 7, 70, 1.5, HZ[12], -6.5, 0.25, 9, 90, -0.5, 0, 0, 1, 11, 110, 0) + (0,) * 6)
        self.assertIn("3 groups in the compressor", self.run_it("show", self.out).stdout)

    def test_which_machine(self):
        """Windows' log says it, once its part has ended well; the same device twice is one. With none or two nothing is written, and the log's other lines are not shown."""
        for machine in ("0123-0A", "0123-0B", "0817-0E"):
            self.put(tuning(), machine)
        others = ("Hardware Id  = " + DEVICE.format("0817", "0E"), "{Select Drivers - " + DEVICE.format("0817", "0E") + "&0}", "Parent Device: " + DEVICE.format("0817", "0E"), "{Configure Device - exit(0x00000000)}", "somebody's secret")
        good = section(*others, configured("0123-0b"), *others)
        for log in (good, good + good, section(configured("0817-0E"), end="FAILURE(0x000001f)") + good, ">>>  [cut off]\n" + configured("0817-0E") + "\n" + good, good + configured("0817-0E"), good.encode() + b"\xff\0\xfe" * 1000):
            self.log(log)
            self.assertEqual(self.read()[3], b"0123-0B\0")
            self.out.unlink()
        for log, why in (("", "no Windows says"), (section(*others), "no Windows says"), (good + section(configured("0123-0A")), "more than one"), (section(configured("0123-0A"), configured("0817-0E")), "more than one"),
                         (section(configured("0999-0A")), "no tuning for this machine, 0999-0A"), (section(configured("0123-0C")), "0123-0C"), (section(configured("123-0A")), "no Windows says"), (section(configured("0123-0AB")), "no Windows says"),
                         (good.replace("0FCD", "0C29"), "no Windows says"), (good.encode("utf-16"), "no Windows says")):
            self.log(log)
            got = self.run_it("read", self.out, self.windows)
            self.assertEqual((got.returncode, got.stdout, self.out.exists()), (1, "", False))
            self.assertIn(why, got.stderr)
            self.assertNotIn("secret", got.stderr)
        (self.windows / "INF/setupapi.setup.log").unlink()
        self.assertIn("no Windows says", self.read())

    def test_second_log(self):
        """The log of the devices says it in another way. Both together have to name one machine."""
        for machine in ("0123-0A", "0123-0B"):
            self.put(tuning(), machine)
        says = lambda machine, end="] and started (ConfigFlags = 0x00000000).": "     set:      QCASD\\STATIC0\\6&1234&0&0 -> Configured [oem99.inf:" + DEVICE.format(*machine.split("-")) + ",Audio.NTarm64" + end + "\n"
        self.log("somebody's secret\n" + says("0123-0b"), "setupapi.dev.log")
        self.assertIn("more than one", self.read())
        (self.windows / "INF/setupapi.setup.log").unlink()
        self.assertEqual(self.read()[3], b"0123-0B\0")
        self.log(section(configured("0123-0b")))
        self.assertEqual(self.read()[3], b"0123-0B\0")
        (self.windows / "INF/setupapi.setup.log").unlink()
        self.out.unlink()
        for log in (says("0123-0b", "] but not started (Code 10)."), says("0123-0b").replace("Configured", "Offered"), says("0123-0b").replace("0FCD", "0C29"), says("0123-0b") + says("0123-0A")):
            self.log(log, "setupapi.dev.log")
            got = self.read()
            self.assertTrue("no Windows says" in got or "more than one" in got, got)

    def test_newest(self):
        """Of several packages the newest tuning, by the date in it and not by the names."""
        self.put(tuning("12/30/2025 10:00:00", boost=16), package="dax3_ext_qc.inf_arm64_ffff")
        self.put(tuning("02/01/2026 10:00:00", boost=32), package="dax3_ext_qc.inf_arm64_0000")
        self.put(tuning("12/31/2026 10:00:00", boost=48), package="other.inf_arm64_0000")
        self.assertEqual(self.read()[86], 2)

    def test_what_it_does_not_understand(self):
        for text, why in ((tuning(kind="voice"), "no profile"), (tuning(curve=[CURVE[0][:19], CURVE[1]]), "equalizer"), (tuning(curve=[[400] * 20] * 2), "too much"), (tuning(limit=f'value="{words([16] * 20)}"'), "limit"),
                          (tuning(limit='preset="missing"'), "limits"), (tuning(limit='preset="x\'] | //*"'), "limits"), (tuning(boost="1 dB"), "loudness"), (tuning(squeeze=1, agc=1), "by itself"), (tuning(squeeze=1, count=5), "counted"), (tuning(squeeze=1, count=0), "counted"), (tuning(squeeze=1, count=2), "end elsewhere"), (tuning(squeeze=1, count=4), "end elsewhere"), (tuning(squeeze=1, groups=["1,2,3"] * 3), "another way"),
                          (tuning(squeeze=1, groups=["12,0,9000,1,1,0", "5,0,9000,1,1,0", "20,0,9000,1,1,0"]), "order"), (tuning(squeeze=1, groups=["5,-90,9000,15000,27000,0"] * 3), "times"), (tuning(squeeze=1, count=1, groups=["20,-90,0,1,1,0"]), "out of range"),
                          (tuning(filters='<filter speaker="0" enabled="1" type="2" f0="100" gain="0" q="1"/>'), "not known"),
                          (tuning(filters='<filter speaker="2" enabled="1" type="1" f0="100" gain="0" q="1"/>'), "out of range"), (tuning(filters='<filter speaker="0" enabled="1" type="1" f0="100" gain="0" q="1"/>' * 9), "too many")):
            self.put(text)
            self.assertIn(why, self.read(), why)
        for text in ("", "<a/>", "no xml", tuning().replace("</device_data>", ""), "<device_data>" + "<x/>" * 400000 + "</device_data>"):
            self.put(text)
            self.assertIn("no tuning", self.read())

    def test_switched_off(self):
        """An equalizer or filters that are off count for nothing, and a row may be given by name."""
        self.put(tuning(eq=0, peq=0, limit='preset="nothing"'))
        v = self.read()
        self.assertEqual((v[4:6], set(v[26:86])), ((0, 0), {0.0}))

    def test_opens_nothing_else(self):
        """A tuning cannot have another file read into it."""
        secret = self.windows.parent / "secret"
        secret.write_text(words(LIMIT))
        self.put(tuning(head=f'<!DOCTYPE device_data [<!ENTITY other SYSTEM "file://{secret}">]>').replace("</device_data>", "<note>&other;</note></device_data>"))
        got = self.run_it("read", self.out, self.windows)
        self.assertNotIn(words(LIMIT), got.stdout + got.stderr)
        source = (ROOT / "drivers/audio/factory/FactoryReader.m").read_text()
        self.assertEqual(source.count("dataWithContentsOfFile"), 2)
        self.assertEqual(source.count("writeToFile"), 1)
        self.assertEqual(source.count("fopen("), 1)
        self.assertEqual(source.count("1.0 / 16"), 1)

    def test_install(self):
        """install.sh: PASS with the values in place, or why not and everything as it was. It shows none of them, and asks no driver."""
        place = self.windows.parent / "session"
        place.mkdir()
        shutil.copy(self.tool, place)
        db = self.windows.parent / "db"
        text = (ROOT / "drivers/audio/factory/install.sh").read_text()
        self.assertNotIn("sysctl", text)
        for was, now in (("folder=/private/var/db/surface-2076\n", f"folder={db}\n"), ('"0 0 644 Regular File"', f'"{os.getuid()} {os.getgid()} 644 Regular File"'), ('"0 Directory"', f'"{os.getuid()} Directory"'),
                         ("sudo -n ", ""), ("chown root:wheel ", "true "), ("export PATH=", f"export PATH={self.windows.parent}/bin:")):
            self.assertEqual(text.count(was), 1, was)
            text = text.replace(was, now)
        (place / "install.sh").write_text(text)
        file = db / "factory.dat"

        def install(*more):
            done = subprocess.run(["bash", place / "install.sh", *more], capture_output=True, text=True)
            self.assertEqual(done.stderr, "")
            self.assertRegex(done.stdout, r"\A(PASS|STOP): [^\n]*\n\Z")
            self.assertEqual(done.returncode, int(done.stdout.startswith("STOP")))
            self.assertFalse(Path(f"{file}.new").exists())
            return done.stdout

        self.put(tuning(squeeze=1))
        self.assertIn("devices.sh --install first", install(self.windows))
        db.mkdir()
        self.assertEqual(install(self.windows), "PASS: in place, for the next start\n")
        first = file.read_bytes()
        self.read()
        self.assertEqual((first, file.stat().st_mode & 0o777), (self.out.read_bytes(), 0o644))
        self.assertIn("there already", install(self.windows))
        file.chmod(0o666)                       # the driver would not read that one
        self.assertIn("in place", install(self.windows))
        self.put(tuning(boost=80, squeeze=1))   # others
        self.assertIn("in place", install(self.windows))
        second = file.read_bytes()
        self.assertNotEqual(second, first)
        # Whatever is wrong: what was there stays.
        self.put(tuning(curve=[[400] * 20] * 2))
        self.assertIn("too much", install(self.windows))
        self.put(tuning())
        self.log("")
        self.assertIn("no Windows says", install(self.windows))
        self.log(section(configured("0123-0a")))
        tools = self.windows.parent / "bin"
        tools.mkdir()
        for name, does in (("cp", "exit 1"), ("cp", 'head -c 100 "$1" > "$2"'), ("mv", "exit 1"), ("chmod", "exit 1")):
            (tools / name).write_text("#!/bin/bash\n" + does + "\n")
            (tools / name).chmod(0o755)
            self.assertIn("could not be put", install(self.windows), name)
            self.assertEqual(file.read_bytes(), second, name)
            (tools / name).unlink()
        # Without any Windows: from a file that was kept, named or beside the script, and never from one that is not whole.
        shutil.rmtree(self.windows)
        saved = self.windows.parent / "a kept one"
        saved.write_bytes(first)
        self.assertEqual(install(saved), "PASS: in place, for the next start\n")
        self.assertEqual((file.read_bytes(), file.stat().st_mode & 0o777), (first, 0o644))
        (place / "factory.dat").write_bytes(second)
        self.assertIn("in place", install())
        self.assertEqual(file.read_bytes(), second)
        for bad in (first[:-1], first[:-1] + bytes([first[-1] ^ 1]), b""):
            saved.write_bytes(bad)
            self.assertRegex(install(saved), "not whole|another length")
            self.assertEqual(file.read_bytes(), second)
        with (place / "surface-factory-sound").open("ab") as program:
            program.write(b"more")
        self.assertIn("not whole", install(self.windows))
        self.assertEqual(file.read_bytes(), second)
        self.assertEqual((install("--remove"), file.exists()), ("PASS: removed\n", False))

    def test_off_by_itself(self):
        """Nothing puts the reader or the values on a machine, and having them switches nothing on."""
        self.assertNotIn("surface-factory-sound", (ROOT / "installer/devices.py").read_text())
        driver = (ROOT / "drivers/audio/SurfaceAudio.cpp").read_text()
        take = driver[driver.index("bool takeMaker("):driver.index("void start()")]
        self.assertNotIn("parts", take)
        # For everybody there is one name, and it goes through SoundWord; the others are root's.
        everybody = [line for line in driver.splitlines() if "CTLFLAG_ANYBODY" in line]
        self.assertEqual(len(everybody), 1)
        self.assertIn("_debug, OID_AUTO, surface_sound_factory, ", everybody[0])
        self.assertIn("SoundWord::take(word, unsigned(req->newlen), speech.maker, speech.set.parts, other)", driver)
        # The thread that plays never looks at the values itself: that takes milliseconds.
        plugin = (ROOT / "drivers/audio/hal/SurfaceAudioPlugIn.c").read_text()
        play = plugin[plugin.index("static bool factoryWaits"):plugin.index("/* Before anybody plays. */")] + plugin[plugin.index("static void voiceTurn"):plugin.index("/* ---- IO lifecycle")]
        for slow in ("factory_check", "factory_prepare", "factoryLook", "pthread_mutex"):
            self.assertNotIn(slow, play)


if __name__ == "__main__":
    unittest.main()
