# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
import ast
from hashlib import sha256
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "diagnostics"), str(ROOT / "kernel")]
import collection
import report
import firmware


def boot(*lines, name="A"):
    return [{"bootUUID": name, "eventMessage": "Surface M61 " + line} for line in lines]


BOARD = "tablet board=ff pci=304 fabric=1f"
PANEL = "panel stage=11 clocks=3 caps=605 mode=2 level=768 maximum=2047 writes=2 intr=8"
TOUCH = ("touch stage=9 clocks=1f fw=300 cfg=21 scl=502c16 pads=401 gpio=7 result=0 state=8 failure=0 "
         "dlen=1120 maxin=64 reports=9 errors=0 nacks=0")
INPUT = "input contacts=4 lifts=4 sent=8 refused=0 lost=0 zones=f turns=1 target=1 applied=1"
MASK = "temp scan=1 mask=5 channel=0 raw=5 decic=0 error=0"
TEMP = "temp scan=1 mask=5 channel=3 raw=2711 decic=-20 error=0"
WIFI = "wifi stage=8 gdsc=80000000 clocks=1f lnk=2011 mapped=1 match=1 cmd=2 pm=0"
BT = ("bt stage=9 wrap=300a0000 fw=200 busy=0 pins=1111 div=1 cfg=0 dfs=0 tx=4 rx=15 "
      "result=5 hci=12 status=0 txerr=0 rxerr=0")


class Tablet(unittest.TestCase):
    def test_r3_scopes(self):
        wcn = "wcn boot=2120117 current=2"
        bridge = "bridge route=2 bases=a id=11017cb klass=604 header=1 buses=10100 cap=40 ltssm=1 reason=0 slot=0"
        scan = "receive identity=1 step=6 result=0 adverts=4 stopped=1 reset=1"
        io = ("transport state=3 node=1 opened=0 opens=1 writes=12 reads=40 outbound=10 "
              "inbound=25 events=2 drops=0 errors=0")
        hid = "sources devices=6 sensors=2 builtin=1 missing=0 invalid=0 kind=3"
        queues = "queues valid=1 desc=16 txlen=16384 rxlen=0 txpending=8 rxpending=0"
        motion = "motion stage=6 scans=1 found=1 samples=6 flat=0 errors=0 turns=1 direction=1 target=1 rc=0"
        rows = boot(BOARD.replace("1f","ff"),wcn,bridge,WIFI,scan,io,hid,queues,motion,INPUT)
        rows += boot(BOARD,wcn.replace("2120117","2220117"),io.replace("events=2","events=0"),
                     scan.replace("adverts=4","adverts=0"),queues,name="B")
        a,b = report.summaries(rows)
        self.assertEqual(a["bridge"]["path"], "ecam-64")
        self.assertEqual(a["wcn"]["execution_environment"],2)
        self.assertEqual(a["sources"]["source"],"simple-orientation")
        for name in ("wifi_mhi","wifi_same_bar","bt_receive","bt_host_io","motion_samples","adsp_reserved"):
            self.assertTrue(a["checks"][name],name)
            self.assertFalse(b["checks"][name],name)
        self.assertFalse(a["checks"]["adsp_receive_queue"])
        self.assertTrue(a["checks"]["auto_turn"])
        self.assertEqual(b["wcn"]["mem_restore"],"failed")
        self.assertNotIn("auto_turn", b["checks"])
        for bad in (bridge.replace("route=2","route=3"),wcn.replace("212","232"),scan.replace("reset=1","reset=0"),
                    io.replace("node=1","node=3"),hid.replace("sensors=2","sensors=8"),
                    queues.replace("valid=1","valid=3"),queues.replace("pending=8","pending=9")):
            self.assertIsNone(report.decode("Surface M61 "+bad),bad)

    def test_r2_comparison(self):
        pci = 4 | 0x800 | 0x1000 | 0x2000 | 0x10000 | 5 << 17 | 3 << 21 | 2 << 25
        r2 = (BOARD.replace("304", format(pci,"x")), TOUCH, INPUT, PANEL, WIFI, BT,
              "finger why=0 item=1467 forms=10 parsed=42 tipbits=0 expected=65 lastid=1 length=65 rejected=0",
              "hid countat=88 countbits=8 polls=12 wrong=0 oversized=0",
              "pcie cfgstatus=10000 confirm=10000 enabled=5 config=4 msi=1 vectors=32 bar=5",
              "motion stage=6 scans=1 found=1 samples=12 flat=0 errors=0 turns=1 direction=1 target=1 rc=0",
              "backlight ready=1 nits=1 slider=0 iomfb=2 swaps=1 applied=2 unchanged=1 errors=0 edge=1",
              "edl event=e length=8 code=0 subcode=23 why=8 credit=1 frames=2 ibs=0",
              "hci features=5 le=1 buffers=5 mtu=1021 packets=8",
              "directory cache=3 cached=10")
        b,=report.summaries(boot(*r2))
        self.assertTrue(b["checks"]["standard_hci"] and b["checks"]["wifi_after_handoff"])
        self.assertTrue(b["checks"]["auto_turn"] and b["finger"]["using_count"])
        self.assertTrue(b["pcie"]["power_complete"])
        self.assertEqual(b["tablet"]["efi_device"]["lanes"], 2)
        self.assertEqual(b["tablet"]["efi_device"]["msi_vectors"], 32)
        self.assertEqual(b["edl"]["reason"], "empty-id")
        self.assertEqual(b["backlight"]["requests"], 4)
        for bad in (r2[-1].replace("3","0"),r2[-2].replace("buffers=5","buffers=4"),
                    r2[-3].replace("credit=1","credit=2"),r2[-5].replace("samples=12","samples=4"),
                    r2[-6].replace("enabled=5","enabled=1"),r2[-8].replace("forms=10","forms=20"),r2[-8].replace("forms=10","forms=b10")):
            self.assertIsNone(report.decode("Surface M61 "+bad),bad)

    def test_firmware_inventory(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            f = root / "hmtnv20.b105"
            data = bytes([2, 16, 0, 0]) + bytes(16)
            f.write_bytes(data)
            digest = sha256(data).hexdigest()
            self.assertEqual(firmware.verified(root, f.name, digest), data)
            f.write_bytes(data[:-1])
            self.assertIsNone(firmware.verified(root, f.name, sha256(data[:-1]).hexdigest()))
            f.rename(root / "copy")
            f.symlink_to(root / "copy")
            self.assertIsNone(firmware.verified(root, f.name, digest))
            self.assertFalse(firmware.inventory(root)["adsp_release_match"])

    def test_radio_and_sensor_evidence(self):
        qca = "qca ver=5 bidresult=5 rom=200 patch=0 bid=10f"
        layout = ("layout report=9 tip=0 xpos=8 xbits=16 xmax=255 ypos=24 ybits=16 ymax=511 "
                  "timeouts=0 skips=2 resets=1 unknown=0 ignored=1")
        rows = boot(BOARD.replace("1f", "3f"), qca, "sensor stage=6 items=1f", layout, "dpcd depth=11 bytes=2")
        rows += boot(BOARD, "qca ver=5 bidresult=6 rom=200 patch=1 bid=0", name="B")
        first, second = report.summaries(rows)
        self.assertEqual(len(first["sensor"]["entries"]), 5)
        self.assertTrue(first["tablet"]["smem_reserved"])
        self.assertEqual(first["layout"]["ybits"], 16)
        inv = {"bt_patch_rom": 512, "bt_variants": ["hmtnv20.b10f"]}
        self.assertEqual(firmware.match(inv, first)["name"], "hmtnv20.b10f")
        self.assertEqual(firmware.match(inv, second)["status"], "unknown-board")
        inv["bt_variants"] = ["hmtnv20.bin"]
        self.assertEqual(firmware.match(inv, first)["status"], "missing-board-file")
        inv["bt_patch_rom"] = 513
        self.assertEqual(firmware.match(inv, first)["status"], "missing-patch-or-rom-mismatch")
        for line in (qca.replace("ver=5", "ver=2"), qca.replace("bid=10f", "bid=0"),
                     "dpcd depth=32 bytes=2", "sensor stage=4 items=1f", layout.replace("16", "17")):
            self.assertIsNone(report.decode("Surface M61 " + line), line)

    def test_input(self):
        """A hand at the display or the pointer is told to the processors' driver."""
        with tempfile.TemporaryDirectory() as work:
            for header, text in (("kern/thread.h", "#pragma once\nvoid thread_wakeup(void *);\n"), ("mach/vm_types.h", "#pragma once\n")):
                (Path(work) / header).parent.mkdir(exist_ok=True)
                (Path(work) / header).write_text(text)
            subprocess.run(["clang++", "-std=c++17", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-Wall", "-Wextra", "-Werror", "-I", work, str(ROOT / "tests/platform/input.cpp"),
                            "-o", f"{work}/input"], check=True)
            self.assertEqual(subprocess.run([f"{work}/input"], check=True, capture_output=True, text=True).stdout, "input sign: ok\n")

    def test_supply(self):
        """CX goes one step below nominal and back, and only the power processor's answer counts."""
        upstream = ROOT / "third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomRpmh.c"
        with tempfile.TemporaryDirectory() as work:
            flags = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-Wall", "-Wextra"]
            subprocess.run(["clang", "-std=c11", *flags, "-c", str(upstream), "-o", f"{work}/rpmh.o"], check=True)
            subprocess.run(["clang++", "-std=c++17", *flags, "-Werror", "-Wno-unused-parameter", str(ROOT / "tests/platform/supply.cpp"), f"{work}/rpmh.o", "-o", f"{work}/supply"], check=True)
            self.assertEqual(subprocess.run([f"{work}/supply"], check=True, capture_output=True, text=True).stdout, "supply: ok\n")

    def test_rails(self):
        """The power chips' supplies are looked at with read commands only, and what is printed of them is what was read."""
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "rails"
            subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            str(ROOT / "tests/platform/rails.cpp"), "-o", str(binary)], check=True)
            self.assertEqual(subprocess.run([str(binary)], check=True, capture_output=True, text=True).stdout, "rails: ok\n")
        said = subprocess.run([sys.executable, str(ROOT / "diagnostics/rails.py")], capture_output=True, text=True, check=True,
                              input="v=1 why=0 supplies=2\n0 01c1 0421 80000000 080700000007c000\n1 05c2 0421 00000000 7003000000040000\n").stdout
        self.assertIn("== on: 1\n  L1B_E0       01c1  high        1800 mV  microphones\n", said)
        self.assertIn("== off: 1\n  L1F_E1       05c2  low          880 mV  reference clocks\n", said)

    def test_power_record(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "powerlog"
            subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            str(ROOT / "tests/platform/powerlog.cpp"), "-o", str(binary)], check=True)
            print(subprocess.run([str(binary)], check=True, capture_output=True, text=True).stdout, end="")
        # The addresses are those of Linux's glymur.dtsi, inside what the Surface's own table gives the bus (0x0c400000, 0x900000).
        source = (ROOT / "platform/PmicRead.h").read_text()
        for name, base, size in (("core", 0x0c400000, 0x1000), ("map", 0x0c403000, 0x8000), ("channels", 0x0c4c0000, 0x40000)):
            self.assertIn(f"{name}At = 0x{base:08x}", source)
            self.assertIn(f"{name}Size = 0x{size:x}", source)
            self.assertTrue(0x0c400000 <= base and base + size <= 0x0cd00000)

    def test_contract(self):
        # rc31: every driver writes its own lines, and no line has two writers.
        files = [ROOT / name for name in collection.TABLET.values()]
        files += [ROOT / "drivers/bluetooth/BluetoothDriver.h", ROOT / "drivers/touch/TouchDriver.h", ROOT / "drivers/wifi/X1EWifi.cpp"]
        source = "\n".join(f.read_text() for f in files)
        version, = re.findall(r'journal\.line\("(Surface M61 revision build=\d+)\\n"\);', source)
        self.assertEqual(report.decode(version), ("revision", {"build": 22}))
        found = {"revision"}
        for literal in re.findall(r'(?:journal|log|platform|gVoice)\.line\(("Surface M61 [^;]*?")\s*,', source, re.S):
            if ";" in literal:
                continue
            fmt = ast.literal_eval("(" + literal + ")")
            self.assertTrue(fmt.endswith("\n"))
            tag = fmt.split()[2]
            if tag == "radioword":          # words of the radio's component (RadioWatch.h), which no report counts
                continue
            self.assertNotIn(tag, found)
            found.add(tag)
            parts = fmt.split()[3:]
            self.assertEqual(report.FIELDS[tag].split(), [p.split("=")[0] for p in parts])
            for pair in parts:
                key, spec = pair.split("=")
                self.assertEqual(report.hexa(tag, key), spec == ("%s" if key == "states" else "%x"), pair)        # one is made of digits before
            values = tuple(0xffffffffffffffff if "%ll" in part else 0xffffffff for part in parts)
            self.assertLess(len(fmt.replace("%ll", "%") % values), 384)
        # Only in older journals: automatic rotation was never started, and its two lines ended with rc30; 27.3-0.2.1 to 0.2.3 looked for
        # the right volume button.
        self.assertEqual(set(report.FIELDS) - found, {"motion", "sources", "buttonpins", "buttonsearch", "buttonmoves"})

    def test_drivers_are_independent(self):
        text = {unit: (ROOT / name).read_text() for unit, name in collection.TABLET.items()}
        for unit, own in text.items():
            for other in collection.TABLET:
                if other not in (unit, "SurfacePlatform"):
                    self.assertNotIn(other + "::", own)
                    self.assertNotIn(f'"{other}"', own)
            if unit != "SurfacePlatform":
                self.assertIn(f"launch<{unit}, &{unit}::", own)
        for word in ("Bluetooth", "TouchDriver", "Journal", "Radio", "Window.h"):
            self.assertNotIn(f"{word}", re.sub(r"//.*", "", text["SurfaceSAM"]), word)
        # Bluetooth and touch are engines of one wrapper. What each may write has to be its own: engine and pins.
        uart = (ROOT / "platform/sam/Uart.h").read_text()
        bt = [(int(a, 16), int(b, 16)) for a, b in re.findall(
            r"\{(0x[0-9a-f]+), (0x[0-9a-f]+)\}", uart.split("btWindows[]")[1].split("};")[0])]
        touch = (ROOT / "drivers/touch/TouchDriver.h").read_text()
        writable = [(int(a, 16), eval(b)) for a, b in re.findall(r"open\((0x[0-9a-f]+),([0-9a-fx*]+),true\)", touch)]
        self.assertEqual((len(bt), len(writable)), (5, 2))
        for a, n in bt:
            for b, m in writable:
                self.assertTrue(a + n <= b or b + m <= a, (hex(a), hex(b)))

    def test_touch_screen(self):
        """27.3-0.0.8: a touch screen of the built-in display, not a mouse."""
        touch = (ROOT / "drivers/touch/TouchDriver.h").read_text()
        display = (ROOT / "drivers/display/SurfaceDisplay.cpp").read_text()
        # WindowServer drops the touches unless both say the same number.
        made = '"44726F69-6456-4D00-0000-%012x"'
        self.assertIn(f"snprintf(uuid, sizeof(uuid), {made}, (2880u << 16) | 1920u);", touch)
        self.assertIn(f"snprintf(uuid, sizeof(uuid), {made}, displaySerial);", display)
        self.assertIn("displaySerial = (w << 16) | h;", display)
        self.assertEqual(touch.count('setProperty("displayUUID", uuid)'), 2)
        event = (ROOT / "kernel/collection.py").read_text().split('personalities["SurfaceTouchEvent"]')[1].split("}\n    spec")[0]
        for word in ('"IOProviderClass": "SurfaceTouchScreen"', '"DeviceUsagePage": 13, "DeviceUsage": 4', '"DigitizerCollectionDispatch": True'):
            self.assertIn(word, event)
        self.assertNotIn("SurfaceTouchPointer", touch + event)
        two = "Surface M61 input contacts=2 lifts=2 sent=1 refused=0 lost=0 zones=0 turns=0 target=0 applied=0"
        self.assertEqual(report.decode(two)[1]["contacts"], 2)      # two fingers at once are one report
        self.assertIsNone(report.decode(two.replace("contacts=2", "contacts=11")))

    def test_summary(self):
        rows = boot(BOARD, PANEL, TOUCH, INPUT, MASK, TEMP, WIFI, BT)
        rows += boot(BOARD.replace("304", "0"), name="B")
        a, b = report.summaries(rows)
        self.assertEqual(a["thermal"]["readings"], {"3": -2.0})
        self.assertEqual(a["input"]["degrees"], 90)
        self.assertTrue(all(a["checks"].values()))
        self.assertFalse(any(b["checks"].values()))
        self.assertNotIn("thermal", b)
        self.assertNotIn("paired", a["checks"])
        self.assertNotIn("connected", a["checks"])

    def test_missing_and_invalid_do_not_pass(self):
        for bad in (TEMP.replace("2711", "0"), TEMP.replace("channel=3", "channel=2"),
                    INPUT.replace("lifts=4", "lifts=6"), PANEL.replace("level=768", "level=9999"),
                    BT.replace("rx=15", "rx=0"), WIFI.replace("match=1", "match=0"),
                    TOUCH.replace("stage=9", "stage=19"), "radio known=1 levels=7",
                    BOARD + " user=abcd"):
            self.assertIsNone(report.decode("Surface M61 " + bad), bad)
        log, = report.summaries(boot(BOARD.replace("ff", "4ff").replace("304", "2"),
                                    MASK, TEMP, "temp scan=2 mask=0 channel=0 raw=0 decic=0 error=2",
                                    PANEL.replace("stage=11", "stage=10"),
                                    INPUT.replace("applied=1", "applied=0"), WIFI.replace(
                                        "stage=8", "stage=5").replace("match=1", "match=0")))
        self.assertFalse(any(log["checks"].values()))
        self.assertEqual(log["tablet"]["conflicts"], ["ITCH"])
        self.assertNotIn("ITCH", log["tablet"]["resources"])
        self.assertEqual(log["thermal"]["readings"], {})
        self.assertEqual(log["wifi"]["step"], "link")
