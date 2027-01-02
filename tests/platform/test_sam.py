# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
import json
import re
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(Path(__file__).resolve().parents[2] / folder) for folder in ("diagnostics", "installer", "kernel")]
import report
import collection
import desktop


UART = ("uart raw=0 subr=4000000 effective=4000000 source=2 proof=1f reject=0 flags=35 parity=0 "
        "lines=c0 rxsize=64 txsize=64 rev=1 type=1 general=2 index=0")
PROBE = "probe acpi=1cf stage=9 wrap=300a0000 fw=201 busy=0 pins=1100 txfifo=16 rxfifo=16 div=1 cfg=2601 dfs=0"
LINK = ("link version=120103 error=0 cid=13 len=4 tx=6 rx=240 ack=6 nak=0 hcrc=0 pcrc=0 "
        "other=0 mismatch=0 timeout=0 retry=0 size=0 txerr=0 rxerr=0")
POWER = ("power n=3 ac=1 state=0 pct=60 rem=30000 full=50000 unit=0 rate=0 mv=12000 "
         "validma=1 ma=0 changes=2 history=5 published=1")


def session(*lines, boot="hidden"):
    return [{"bootUUID": boot, "eventMessage": "kernel: Surface M61 " + line} for line in lines]


class Host(unittest.TestCase):
    def test_transport_and_resource_guards(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / "test"
            for name in ("acpi.c", "tablet_acpi.c", "../wifi/wifi_boot.c", "wifi_reserve.c", "uart_aml.c", "uart.cpp", "votes.cpp", "logstore.cpp", "sam.cpp", "cover.cpp", "charge.cpp", "sleep_look.cpp", "poweroff.cpp", "tablet.cpp", "../wifi/wifi_smmu.cpp", "../wifi/wifi_mhi.cpp"):
                with self.subTest(source=name):
                    cmd = ["clang", "-std=c11"] if name.endswith(".c") else ["clang++", "-std=c++17"]
                    subprocess.run([*cmd, "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                                    HERE / name, "-o", exe], check=True)
                    subprocess.run([exe], timeout=15, check=True)

    def test_look_in_a_sleep(self):
        """The look at the battery in a sleep comes from a processor with its interrupts off: nothing on its way puts a thread to sleep, takes a lock or writes a line."""
        root = HERE.parents[1]
        kernel = (root / "platform/sam/UartKernel.h").read_text()
        still = kernel[kernel.index("struct StillRegisters {"):kernel.index("} // namespace sam")]
        spin = kernel[kernel.index("static void spin("):kernel.index("static uint64_t ms()")]
        driver = (root / "platform/sam/SurfaceSAM.cpp").read_text()
        body = lambda name: driver[driver.index(name):].split("\n}\n")[0]
        way = [still, spin, body("charge::SleepLook::Reading SurfaceSAM::ask("), body("int SurfaceSAM::nap()"), (root / "drivers/battery/SleepLook.h").read_text()]
        sam = (root / "platform/sam/Sam.h").read_text()
        way += [sam[sam.index("struct Link {"):sam.index("// Two notices,")], sam[sam.index("glance(Transport"):]]
        for text in way:
            text = re.sub(r"//.*", "", text)
            for word in ("IOSleep", "IODelay", "IOLock", "IOLog", "platform.line", "log.line", "alloc", "new ", "pace->", "pace.", "doze("):
                self.assertNotIn(word, text)
        # What the kernel takes for a reason to wake, and who keeps the machine awake until the look has been tried.
        self.assertIn("#define X1E_WAKE_TIMER      5", (root / "kernel/patches/xnu-x1e/0038-x1e-s2idle-system-sleep.patch").read_text())
        self.assertEqual(driver.count("SleepHold::set("), 2)         # the battery's, and that of an external disk
        self.assertIn("SleepHold::set(__atomic_load_n(&shared->batteryHold, __ATOMIC_ACQUIRE), !may)", driver)
        # An empty battery: the system has its time before the kernel ends it, and the kernel ends it in any case.
        last = body("void SurfaceSAM::end(")
        self.assertLess(last.index('setProperty("SurfaceEnding"'), last.index("endNow(RB_HALT, seconds, &sooner)"))
        off = (root / "platform/SurfaceOff.cpp").read_text()
        self.assertEqual(off.count("SleepHold::make("), 2)
        self.assertIn("nap ? nap() : 0", (root / "drivers/buttons/SurfaceButtons.cpp").read_text())

    def test_cover_line(self):
        line = ("Surface M61 cover state=4 there=1 given=3 arrivals=1 error=0 why=0 at=5200 keyid=c10 keybytes=119 country=33 padid=c11 padbytes=700 "
                "keyreports=12 keylong=9 padreports=340 padlong=6 refused=0 events=353 other=0 rxerr=0")
        row = report.decode(line)[1]
        self.assertEqual((row["phase"], row["has"], row["keyid"], row["reason"]), ("here", ["keyboard", "touchpad"], 0xc10, "fine"))
        for bad in (("state=4", "state=5"), ("given=3", "given=4"), ("why=0", "why=13"), ("keybytes=119", "keybytes=4000"), (" rxerr=0", "")):
            self.assertIsNone(report.decode(line.replace(*bad)), bad)
        # The driver's own line has these names, in this order.
        source = (Path(__file__).resolve().parents[2] / "platform/sam/SurfaceSAM.cpp").read_text()
        said = "".join(re.findall(r'"([^"]*)"', source[source.index('"Surface M61 cover '):source.index("c.state, unsigned(c.wanted)")]))
        self.assertEqual(re.findall(r"(\w+)=%", said), report.FIELDS["cover"].split())
        self.assertEqual({n for n, f in re.findall(r"(\w+)=%([ux])", said) if f == "x"}, {n for n in report.FIELDS["cover"].split() if n in report.HEX})

    def test_battery_lines(self):
        def said(line):
            row = report.decode("Surface M61 " + line)
            return row and row[1]
        seen = "charger n=3 at=61250 ac=1 adapter=1 step=0 after=0 state=1 pct=57 ma=-910"
        self.assertEqual((said(seen)["what"], said(seen)["ma"]), ("seen", -910))
        self.assertEqual(said("charger n=3 at=64250 ac=1 adapter=2 step=1 after=3000 state=2 pct=57 ma=2100")["what"], "charging")
        self.assertEqual(said("charger n=4 at=99000 ac=0 adapter=0 step=0 after=0 state=1 pct=58 ma=-900")["what"], "gone")
        for bad in (("adapter=1", "adapter=0"), ("step=0", "step=3"), ("n=3", "n=0"), ("pct=57", "pct=101"), ("state=1", "state=16")):
            self.assertIsNone(said(seen.replace(*bad)), bad)
        words = [int.from_bytes(b"V_Batt1".ljust(20, b"\0")[i:i + 4], "little") for i in range(0, 20, 4)]
        name = "tempname channel=9 error=0 " + " ".join(f"n{i}={w:x}" for i, w in enumerate(words))
        self.assertEqual(said(name)["name"], "V_Batt1")
        self.assertEqual(said("tempname channel=4 error=3 n0=0 n1=0 n2=0 n3=0 n4=0")["reason"], "refused")
        for bad in (("channel=9", "channel=17"), ("n4=0", "n4=41414141"), (f"n0={words[0]:x}", "n0=20202020")):
            self.assertIsNone(said(name.replace(*bad)), bad)
        self.assertEqual(said("empty at=900000 pct=2 limit=2 begun=1")["pct"], 2)
        self.assertIsNone(said("empty at=900000 pct=3 limit=2 begun=1"))
        # Charging that is limited on purpose is a state (ACPI, bit 3).
        self.assertFalse(said(POWER.replace("state=0", "state=8"))["charging"])
        self.assertIsNone(said(POWER.replace("state=0", "state=16")))
        a, = report.summaries(session(UART, PROBE, LINK, POWER, seen, name))
        self.assertEqual((a["charger"][0]["what"], a["sensor_names"]), ("seen", {"9": "V_Batt1"}))

    def test_timeline(self):
        names = report.FIELDS["timeline"].split()
        line = "timeline " + " ".join(f"{n}={i * 1000}" for i, n in enumerate(names))
        self.assertEqual(report.decode("Surface M61 " + line), ("timeline", {n: i * 1000 for i, n in enumerate(names)}))
        # rc28's line had no scanout yet.
        old = [n for n in names if n != "scanout"]
        self.assertEqual(report.decode("Surface M61 timeline " + " ".join(n + "=7" for n in old)), ("timeline", dict.fromkeys(old, 7)))
        # The driver's line has these fields, in this order, and every point it reads is set somewhere.
        root = HERE.parents[1]
        source = (root / "diagnostics/SurfaceJournal.cpp").read_text()
        text = source[source.index('"Surface M61 timeline '):]
        text = text[:text.index(";")]
        self.assertEqual(re.findall(r"(\w+)=%u", text), names)
        read = set(re.findall(r'at\("(SurfaceAt\w+)"\)', text))
        self.assertEqual(len(read), len(names) - 1)
        written = set()
        for folder in ("platform", "drivers", "diagnostics"):
            for file in (root / folder).rglob("*"):
                if file.suffix in (".h", ".cpp"):
                    written |= set(re.findall(r'milestone\("(SurfaceAt\w+)"\)', file.read_text()))
        self.assertEqual(read, written)
        self.assertEqual(report.decode("Surface M61 platform found=1 held=1"), ("platform", {"found": 1, "held": 1}))
        self.assertEqual(report.decode("Surface M61 held dropped=0"), ("held", {"dropped": 0}))
        self.assertEqual(report.decode("Surface M61 logcost console=1200 disk=80"), ("logcost", {"console": 1200, "disk": 80}))

    def test_only_physical_dual_port_desktop(self):
        layout = {"system": {"partition": "test"}, "isc": {"partition": "test"}}
        self.assertIn(desktop.SAM_ARG, desktop.boot_args(layout, 3, sam=True).split())
        self.assertNotIn(desktop.SAM_ARG, desktop.boot_args(layout, 3).split())
        self.assertRaises(ValueError, desktop.boot_args, layout, 2, sam=True)
        self.assertRaises(ValueError, desktop.boot_args, layout, 3, sam=True, usb_trace=True)
        self.assertRaises(ValueError, collection.inputs, 2, sam=True)
        self.assertRaises(ValueError, desktop.evidence, HERE, 3, sam=True)
        with tempfile.TemporaryDirectory() as folder, patch.object(collection.kc, "digest", return_value="test"), \
                patch.object(collection, "inputs", return_value={}):
            root = Path(folder)
            rec = dict(source=collection.DESKTOP_PIN, kernel="test", port=3, fileset="test", inputs={},
                       members=[collection.BUNDLE, collection.DISPLAY, collection.AES_COMPAT, collection.AES_EAN,
                                collection.CPU_METAL, collection.ETHERNET, "com.apple.driver.usb.AppleUSBHub",
                                "com.apple.driver.usb.IOUSBHostHIDDevice", "com.apple.driver.usb.AppleUSBHostCompositeDevice",
                                "com.apple.iokit.IOHIDFamily", *collection.TABLET_BUNDLES, collection.WIFI], urs1=True, sam=True)
            path = root / "record.json"
            path.write_text(json.dumps(rec))
            self.assertEqual(desktop.evidence(root, 3, urs1=True, sam=True), path.read_bytes())
            self.assertRaises(ValueError, desktop.evidence, root, 3, urs1=True)
            # rc31: every driver of the tablet has to be there.
            for missing in collection.TABLET_BUNDLES:
                members = [m for m in rec["members"] if m != missing]
                path.write_text(json.dumps(dict(rec, members=members)))
                self.assertRaises(ValueError, desktop.evidence, root, 3, urs1=True, sam=True)


class Logs(unittest.TestCase):
    def test_end_of_the_system(self):
        """27.3-0.1.7: what a start says of the way it will be switched off, and of the input that used to start it again."""
        self.assertEqual(report.decode("Surface M61 samstate awake=b")[1]["awake"], 11)
        pin = report.decode("Surface M61 powerpin why=0 kind=1808 state=1 mode0=0 mode1=128")[1]
        self.assertTrue(pin["high"])
        self.assertFalse(report.decode("Surface M61 powerpin why=0 kind=1808 state=128 mode0=0 mode1=128")[1]["high"])
        for watch in ("", " watch=480"):
            self.assertEqual(report.decode("Surface M61 poweroff why=0 regions=7 pages=11" + watch)[1]["way"], "by the firmware")
        for line in ("powerpin why=6 kind=0 state=0 mode0=0 mode1=0", "poweroff why=6 regions=0 pages=0"):
            self.assertIsNone(report.decode("Surface M61 " + line))

    def test_clock(self):
        line = "Surface M61 clock state=1 why=0 sam=1798608000 calendar=1798608001 up=5"
        row = report.decode(line)[1]
        self.assertEqual((row["result"], row["ahead"]), ("set", -1))
        self.assertIsNone(report.decode(line.replace("why=0", "why=2").replace("state=1", "state=3"))[1]["ahead"])
        self.assertIsNone(report.decode(line.replace("state=1", "state=5")))
        # The driver takes the calendar for unset by the date at which the kernel begins: both have to name the same one.
        root = HERE.parents[1]
        patch = (root / "kernel/patches/drivers/ArmDTPlatform-x1e-rtc-clock.patch").read_text()
        begin, = re.findall(r"\+  long fClockBaseSecs = (\d+)L;", patch)
        self.assertIn(f"begin = {begin};", (root / "platform/sam/Sam.h").read_text())

    def test_refresh_that_varies(self):
        line = ("Surface M61 vary asked=3 unread=0 dprev=14 ports=41 spread=10 psr=4 psrcaps=3b psron=0 replay=1 avrcontrol=0 avrmode=0 avrtrigger=0 "
                "avrtotal=0 takeover=1000000")
        row = report.decode(line)[1]
        self.assertEqual((row["follows"], row["told"], row["self_refresh"], row["panel_replay"], row["takeover"]), (True, False, 4, True, 1 << 24))
        row = report.decode(line.replace("unread=0", "unread=3"))[1]
        self.assertEqual((row["follows"], row["told"], row["panel_replay"]), (None, None, True))
        self.assertIsNone(report.decode(line.replace("asked=3", "asked=2"))[1]["follows"])
        for bad in (line.replace("asked=3", "asked=4"), line.replace("unread=0", "unread=20"), line.replace("ports=41", "ports=141")):
            self.assertIsNone(report.decode(bad), bad)
        source = (HERE.parents[1] / "diagnostics/SurfaceJournal.cpp").read_text()
        written = re.search(r'"Surface M61 vary ([^"]*)\\n"', source)[1]
        self.assertEqual([p.split("=")[0] for p in written.split()], report.FIELDS["vary"].split())

    def test_still_picture(self):
        """27.3-0.2.1: long refreshes, what the journal says of them, and that no flush goes past the one that ends them."""
        row = report.decode("Surface M61 still result=0 ready=1 off=0 milli=29932 cut=4 back=119728 sinkbefore=1017777 sinklong=1017777 times=12 ms=90000")[1]
        self.assertEqual((row["reason"], row["sinklong"]), ("proven", 0x1017777))
        self.assertEqual(report.decode("Surface M61 still result=8 ready=0 off=0 milli=29932 cut=19000 back=0 sinkbefore=1017777 sinklong=1017777 times=0 ms=0")[1]["reason"], "does-not-end")
        self.assertIsNone(report.decode("Surface M61 still result=8 ready=1 off=0 milli=0 cut=0 back=0 sinkbefore=0 sinklong=0 times=0 ms=0"))
        source = (HERE.parents[1] / "diagnostics/SurfaceJournal.cpp").read_text()
        written = re.search(r'"Surface M61 still ([^"]*)\\n"', source)[1]
        self.assertEqual([p.split("=")[0] for p in written.split()], report.FIELDS["still"].split())
        enum = (HERE.parents[1] / "drivers/display/PanelStill.h").read_text().split("enum : unsigned {", 1)[1].split("}", 1)[0]
        self.assertEqual(len(enum.split(",")), len(report.STILL_WHY))
        engine = (HERE.parents[1] / "drivers/display/DisplayEngine.h").read_text()
        # What is flushed goes one way, which ends a long refresh; the other word is for the length of the refreshes alone (relength), and shows nothing.
        self.assertEqual(re.findall(r"put\(flush,\w+\)", engine), ["put(flush,mask)", "put(flush,intfBit)"])
        for tag in ("follow", "followuse"):
            written = re.search(rf'"Surface M61 {tag} ([^"]*)\\n"', source)[1]
            self.assertEqual([p.split("=")[0] for p in written.split()], report.FIELDS[tag].split())
        enum = (HERE.parents[1] / "drivers/display/FollowProof.h").read_text().split("enum : unsigned {", 1)[1].split("}", 1)[0]
        self.assertEqual(len(enum.split(",")), len(report.FOLLOW_WHY))


    def test_fan(self):
        line = "Surface M61 fan n=1 at=9000 rpm=0 why=0 reported=0 given=2 orders=0"
        row = report.decode(line)[1]
        self.assertEqual((row["turning"], row["profile"], row["sam_profile"], row["refused"]), (False, "balanced", "none", []))
        row = report.decode(line.replace("rpm=0", "rpm=2900").replace("reported=0", "reported=1").replace("orders=0", "orders=2"))[1]
        self.assertEqual((row["turning"], row["sam_profile"], row["refused"]), (True, "balanced", ["thermal"]))
        for bad in (line.replace("why=0", "why=13"), line.replace("given=2", "given=5"), line.replace("orders=0", "orders=100"), line + " least=0", line.replace("rpm=0", "rpm=65536")):
            self.assertIsNone(report.decode(bad), bad)

    def test_uart_diagnostics(self):
        probe = PROBE.replace("acpi=1cf", "acpi=1df")
        good, = report.summaries(session(UART, probe, LINK, POWER))
        self.assertEqual(good["result"], "ac-cycle-recorded")
        uart = good["uart"]
        self.assertEqual((uart["raw"], uart["effective"], uart["origin"]), (0, 4000000, "SUBR/_INI"))
        self.assertEqual((uart["data_bits"], uart["stop_bits"], uart["flow"]), (8, 1, "rts-cts"))
        self.assertEqual(uart["lines"], 192)
        for changed in (UART.replace("proof=1f", "proof=17"), UART.replace("source=2", "source=1"),
                        UART.replace("reject=0", "reject=20"), UART.replace("flags=35", "flags=34")):
            failed, = report.summaries(session(changed, probe, LINK, POWER))
            self.assertEqual(failed["result"], "inconsistent-uart")
        self.assertIsNone(report.decode("Surface M61 " + UART.replace("lines=c0", "lines=100")))
        self.assertIsNone(report.decode("Surface M61 " + UART[:-2]))

    def test_blocked_before_first_query(self):
        probe = PROBE.replace("acpi=1cf stage=9", "acpi=1eb stage=0")
        idle = "link " + " ".join(k + "=0" for k in report.FIELDS["link"].split())
        old, = report.summaries(session(probe, idle))
        self.assertEqual(old["probe"]["flow"], "unknown")
        self.assertEqual(old["link"]["result"], "not-attempted")
        bad = UART.replace("effective=4000000 source=2 proof=1f reject=0", "effective=0 source=0 proof=17 reject=1")
        blocked, = report.summaries(session(bad, probe, idle))
        self.assertEqual(blocked["result"], "blocked-acpi")
        self.assertEqual(blocked["uart"]["reasons"], ["rate"])
        self.assertNotIn("_INI", blocked["uart"]["verified"])

    def test_independent_files_and_incomplete_shutdown(self):
        with tempfile.TemporaryDirectory() as temp:
            data = Path(temp)
            folder = data / "private/var/log"
            folder.mkdir(parents=True)
            valid = folder / "surface-m61-00.log"
            content = "".join("Surface M61 " + line + "\n" for line in (PROBE, LINK, POWER))
            valid.write_text(content)
            (folder / "surface-m61-01.log").write_text(content[:-1])
            (folder / "surface-m61-02.log").symlink_to(valid)
            (folder / "surface-m61-03.log").write_text(content + "X" * 65536)
            a, b = report.summaries(report.journals(data))
            # Since 27.3-0.0.1 the version is in the name, and the first boot of one has no number.
            for name in ("0.0.10", "0.0.2-0001", "0.0.2"):
                (folder / f"surface-devices-27.3-{name}.log").write_text(content)
            self.assertEqual([r["bootUUID"] for r in report.journals(data)][-9::3],
                             [f"surface-devices-27.3-{n}.log" for n in ("0.0.2", "0.0.2-0001", "0.0.10")])
            self.assertEqual(a["result"], "ac-cycle-recorded")
            self.assertEqual(b["result"], "incomplete")

    def test_cycles_from_one_boot_only(self):
        rows = session(PROBE, LINK, POWER.replace("changes=2 history=5", "changes=0 history=1"))
        rows += session(POWER, boot="second")
        rows += session(PROBE, LINK, POWER, boot="third")
        a, b, c = report.summaries(rows)
        self.assertEqual(a["result"], "awaiting-ac-cycle")
        self.assertEqual(b["result"], "reading")
        self.assertEqual(c["result"], "ac-cycle-recorded")
        self.assertFalse(c["samples"][-1]["charging"])
        self.assertNotIn("third", json.dumps(c))

    def test_failures_do_not_pass(self):
        for changes in ("pct=0", "full=0", "unit=3", "n=0", "state=3", "ac=0", "history=99"):
            key = changes.split("=")[0]
            bad = " ".join(changes if x.startswith(key + "=") else x for x in POWER.split())
            self.assertEqual(list(report.summaries(session(bad))), [])
        self.assertEqual(list(report.summaries(session(POWER + " unknown=1", POWER[:-5]))), [])
        failed, = report.summaries(session(PROBE, LINK, POWER, LINK.replace("error=0", "error=2")))
        self.assertEqual(failed["result"], "query-no-response")
        unbound, = report.summaries(session(PROBE, LINK, POWER.replace("published=1", "published=0")))
        self.assertEqual(unbound["result"], "read-only-no-publisher")
        blocked, = report.summaries(session(PROBE.replace("acpi=1cf stage=9", "acpi=40 stage=0")))
        self.assertEqual(blocked["result"], "blocked-acpi")
        self.assertIn("UR23-route", blocked["probe"]["missing"])

    def test_private_input_is_discarded(self):
        rows = session(PROBE, LINK, POWER.replace("validma=1", "validma=0"))
        rows += session("unrelated-user-data", "link version=private error=0")
        result, = report.summaries(rows)
        self.assertIsNone(result["samples"][0]["ma"])
        self.assertNotIn("hidden", json.dumps(result))
        self.assertNotIn("unrelated", json.dumps(result))
