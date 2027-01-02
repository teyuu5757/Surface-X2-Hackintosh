# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The disk inside the machine: the loader's question, the reader on a model, the driver's lines, and that only our own partitions can be written."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "diagnostics"), str(ROOT / "tests/storage")]
import real_lines
import report

READER = (ROOT / "drivers/storage/NvmeDisk.h").read_text()
STREAM = (ROOT / "drivers/storage/NvmeStream.h").read_text()
DRIVER = (ROOT / "drivers/storage/SurfaceNVMe.cpp").read_text()
BOARD = (ROOT / "drivers/storage/DiskBoard.h").read_text()
LANES = (ROOT / "drivers/storage/DiskLanes.h").read_text()
WIFI = (ROOT / "drivers/wifi/WifiBoard.h").read_text()


def code(text):
    return re.sub(r"//.*", "", text)


class Storage(unittest.TestCase):
    def test_models(self):
        with tempfile.TemporaryDirectory() as work:
            real_lines.ours(work)
            for name in ("nvme.cpp", "health.cpp", "nap.cpp", "disk_boot.c"):
                cc = ["clang++", "-std=c++17"] if name.endswith("cpp") else ["clang", "-std=c11"]
                subprocess.run([*cc, "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                                "-I", work, str(Path(__file__).with_name(name)), "-o", f"{work}/t"], check=True)
                print(subprocess.run([f"{work}/t"], check=True, timeout=60, capture_output=True, text=True).stdout, end="")

    def test_last_words_ask_nobody(self):
        """In a crash nothing may wait, take memory or call another driver by name: 27.3-1.1.10 to 1.1.14 did, and none of their crashes left a word. The emulator does it for real: off WORK crash."""
        source = (ROOT / "drivers/storage/SurfaceNVMe.cpp").read_text()
        body = source[source.index("void SurfaceNVMe::crashed()"):]
        body = re.sub(r"#if M5_PORT == 2\n.*?#endif\n", "", body[:body.index("\n}\n")], flags=re.S)
        self.assertNotRegex(re.sub(r"//.*", "", body), r"platform\b|callPlatformFunction|IOLock|IOMalloc|IOSleep|IOLog|new \(|copyProperty|OSSymbol")
        self.assertIn("if (before > 1) return;", body)
        listen = source[source.index("void SurfaceNVMe::listen()"):source.index("x1e_klog_flush_fn = crashed;")]
        self.assertIn("kept = platform.shared();", listen)

    def test_writes_only_ours(self):
        """One place rings the disk's bell for a command, behind the list of what may be asked and of where it may be written."""
        text = code(READER)
        self.assertEqual(re.findall(r"enum Command[^{]*\{([^}]*)\}", text), [" CreateSubmission = 1, GetLogPage = 2, CreateCompletion = 5, Identify = 6, SetFeatures = 9, GetFeatures = 10 "])
        self.assertEqual(re.findall(r"enum Data[^{]*\{([^}]*)\}", text), [" Flush = 0, Write = 1, Read = 2, Free = 9 "])
        self.assertIn("return queue ? command == Read || (writes && (command == Write || command == Flush || command == Free))\n                     : "
                      "command == CreateSubmission || command == GetLogPage || command == CreateCompletion || command == Identify || command == SetFeatures || command == GetFeatures;", text)
        self.assertEqual(len(re.findall(r"io\.set\(A::Registers, 0x1000", text)), 2)        # its bell, and that of the answers
        self.assertEqual(len(re.findall(r"what \| number << 16", text)), 1)
        body = text[text.index("unsigned send("):text.index("bool answered(")]
        # Of the log pages only the disk's account of its state: 512 bytes, for the whole disk, to a place of its own (health.cpp tries the others).
        self.assertIn("if (looks && (space != DiskHealth::everywhere || to != healthAt || a != DiskHealth::ask || b || c || n != 1)) return Refused;", body)
        self.assertNotIn("erial", (ROOT / "drivers/storage/HealthNote.h").read_text().split("#pragma once")[1])
        order = [body.index(w) for w in ("if (!allowed(q, what, own.count && (!visitor || whole))", "if (q && what == Write && !own.holds(uint64_t(b) << 32 | a, (c & 0xffff) + 1)) return Refused;",
                                         "for (unsigned i = 0; i <= a; ++i) if (const uint8_t *r = at(to + 16 * i); word(r) || !own.holds(two(r + 8), word(r + 4))) return Refused;", "io.set(")]
        self.assertEqual(order, sorted(order))
        # The bell for commands is in SEND alone, and SEND is called in two places: for the start, and for a lane (once for the list of free places).
        self.assertEqual(body.count("io.set("), 1)
        self.assertEqual(re.findall(r"return send\(|= send\(", text), ["= send(", "return send(", "return send(", "= send("])
        # And once more for the kernel's last words, which knows only Write.
        self.assertEqual(re.findall(r"if \((send\(1, \w+),", text), ["send(1, Write"])
        self.assertEqual(len(re.findall(r"\bsend\(", text)), 6)
        # OWN is filled in one place, from the disk's table after both its sums were right, and emptied unless everything about it was.
        # And in THEIRS, for a disk behind a cable, of which all may be written or nothing, as its caller says.
        self.assertEqual(len(re.findall(r"own\.part\[", text)), 2)
        self.assertEqual(len(re.findall(r"\bown = ", text)), 2)
        theirs = text[text.index("unsigned theirs(unsigned rc)"):text.index("unsigned owned(")]
        self.assertIn("own = {};", theirs)
        self.assertIn("if (!rc && whole) { own.part[0] = {0, sectors}; own.count = 1; }", theirs)
        self.assertEqual(re.findall(r"(?<!unsigned )\bwhole = (\w+)", text), ["false", "writes"])
        self.assertIn("return visitor ? theirs(rc) : rc;", text)
        table = text[text.index("unsigned table(unsigned shift)"):text.index("unsigned theirs(")]
        order = [table.index(w) for w in ("crc(p, size, 16) != word(p + 16)", "crc(at(dataAt), total) != want", "ownedWhy = owned(", "if (ownedWhy) own = {};")]
        self.assertEqual(order, sorted(order))
        asked = re.findall(r"(?:ask|fetch)\((\d), (\w+),", text)
        self.assertEqual(sorted(set(asked)), [("0", "CreateCompletion"), ("0", "CreateSubmission"), ("0", "GetFeatures"), ("0", "Identify"), ("0", "SetFeatures"), ("1", "Read")])
        # Of the features only the disk's own rest and the memory it was lent, on or off; nothing that outlives the start.
        self.assertIn("const bool lends = !q && what == SetFeatures && a == lentMemory && lent;\n        "
                      "if (!q && what == SetFeatures && ((a != restByItself && !lends) || b > 1 || c != (lends && b ? lent : 0) || n != 1)) return Refused;", body)
        self.assertIn("restByItself = 0x0c, lentMemory = 0x0d;", text)
        self.assertIn("if (asks && (a != whichState || b || c || n != 1)) return Refused;", body)
        self.assertIn("whichState = 0x02;", text)
        self.assertEqual(re.findall(r"alone\((\w+), (?:lba|0)", text), ["Read", "Write", "Flush"])
        # What the system asks for goes through BEGIN of the reader, for one of these four.
        self.assertEqual(sorted(set(re.findall(r"Reader::(Read|Write|Flush|Free|Identify|Create\w+)", code(LANES)))), ["Flush", "Free", "Read", "Write"])
        self.assertIn("(what != Read && what != Write && what != Flush && what != Free)) return Refused;", text)
        self.assertEqual(len(re.findall(r"reader\.begin\(", code(LANES))), 3)
        # The driver has no other way to the disk, and refuses before the queue what is not ours.
        driver = code(DRIVER)
        self.assertIn("reportWriteProtection(bool *is) override { *is = !writes;", driver)
        self.assertIn("disk->writes = reader.own.count;", driver)
        ways = dict(re.findall(r"IOReturn (?:SurfaceNVMeDisk::)?(do\w+|setWriteCacheState)\([^)]*\)[^{;]*\{([^}]*)", driver))
        self.assertEqual(set(ways), {"doEjectMedia", "doFormatMedia", "setWriteCacheState", "doUnmap", "doSynchronize", "doAsyncReadWrite"})
        for name in ("setWriteCacheState", "doFormatMedia", "doEjectMedia"):
            self.assertIn("return kIOReturnUnsupported;", ways[name])
        body = driver[driver.index("IOReturn SurfaceNVMeDisk::doAsyncReadWrite"):driver.index("IOReturn SurfaceNVMeDisk::doSynchronize")]
        order = [body.index(w) for w in ("R::judge(kind, first, count, sectors, driver->own())", "if (verdict) {", "driver->ask(r)")]
        self.assertEqual(order, sorted(order))
        # Places that are free: every one of them is judged before the first is sent, and by the rule for writes.
        body = driver[driver.index("IOReturn SurfaceNVMeDisk::doUnmap"):driver.index("IOReturn SurfaceNVMeDisk::doSynchronize")]
        order = [body.index(w) for w in ("if (!frees) return kIOReturnUnsupported;", "R::judge(R::Free, places[i].blockStart, places[i].blockCount, sectors, driver->own())", "if (verdict) return", "driver->free(")]
        self.assertEqual(order, sorted(order))
        self.assertIn("if (!pace.may(from)) {", driver)
        self.assertIn("((kind == Write || kind == Free) && own.holds(first, count))", (ROOT / "drivers/storage/DiskRequest.h").read_text())
        self.assertIn("disk->frees = disk->writes && reader.frees;", driver)
        for word in ("0x1000", "doorbell", "Registers, 0x"):
            self.assertNotIn(word, driver)
        # Of the SMMU one register is written: that there are commands.
        self.assertEqual(re.findall(r"io\.set\(DiskArea::Smmu, (0x\w+)", code(STREAM)), ["0x98"])
        self.assertNotIn("A::Smmu, 0x98", text)
        # No access of the disk before its table is made: the one place that allows it comes after. Only the emulator has no SMMU.
        self.assertEqual(len(re.findall(r"command\(A::Disk, diskCommand \| 6", text)), 1)
        order = text[text.index("unsigned run("):text.index("private:")]
        self.assertLess(order.index("if (!why && Map::fenced) why = apart()"), order.index("why = talk()"))
        self.assertIn("static constexpr bool fenced = true;", text)
        self.assertIn('#if M5_PORT != 2\n#error "only for the emulator"', (ROOT / "tests/storage/VirtBoard.h").read_text())
        self.assertIn("const unsigned rc = stream.set(who, extent() / page);\n        io.given(!rc);\n        if (rc) return Table;", text)
        # The number is the inside disk's unless VISIT gives another one, and VISIT is called by drivers/usb4 alone.
        self.assertEqual(re.findall(r"\bwho = (\w+(?:::\w+)?);", text), ["Map::who", "who_"])
        self.assertNotIn(".visit(", (ROOT / "drivers/storage/SurfaceNVMe.cpp").read_text())
        # Registers of the controller that are written: its control word, its first queues, the bells.
        self.assertEqual(sorted(set(re.findall(r"io\.set\(A::(\w+), (0x\w+)", text))),
                         [("Registers", a) for a in ("0x1000", "0x14", "0x24", "0x28", "0x2c", "0x30", "0x34")])

    def test_last_words(self):
        """What the kernel says when it crashes: the file for it, the way there and the way back (last.cpp, installer/last_words.py)."""
        with tempfile.TemporaryDirectory() as work:
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            str(Path(__file__).with_name("last.cpp")), "-o", f"{work}/t"], check=True)
            tool = [sys.executable, str(ROOT / "installer/last_words.py")]
            subprocess.run([*tool, "make", f"{work}/file"], check=True)
            self.assertNotEqual(subprocess.run([*tool, "read", f"{work}/file"], capture_output=True).returncode, 0)
            print(subprocess.run([f"{work}/t", f"{work}/file", f"{work}/image"], check=True, timeout=60, capture_output=True, text=True).stdout, end="")
            said = subprocess.run([*tool, "read", f"{work}/image"], check=True, capture_output=True, text=True).stdout.splitlines()
            self.assertIn("'version': '27.3-0.7.4', 'times': 2", said[0])
            self.assertEqual(said[-3:], ["panic(cpu 3 caller 0x1): life 2", "end", ""])
            self.assertEqual(said[1:26], [f"[{n}] line" for n in range(59975, 60000)])

    def test_helpers(self):
        """27.3-0.2.7: the threads that help copy and answer. None of them can reach the disk: one thread decides and talks to it."""
        driver, lanes = code(DRIVER), code(LANES)
        help_ = driver[driver.index("void SurfaceNVMe::help()"):]
        help_ = help_[:help_.index("\n}\n")]
        self.assertIn("do lanes.run(j); while (crew.pull(j));", help_)
        for word in ("reader", "lanes.step", "board.set", "line."):
            self.assertNotIn(word, help_)
        run = lanes[lanes.index("void run(const Job &j)"):]
        run = run[:run.index("\n    }\n")]
        self.assertNotIn("reader", run)
        # Counted as asleep before the last look for a job, with the lock held.
        order = [help_.index(w) for w in ("IOLockLock(bench)", "count(sleepers, 1)", "if (crew.empty()) IOLockSleep(bench")]
        self.assertEqual(order, sorted(order))
        # Those lines themselves, with real threads.
        hand = driver[driver.index("bool SurfaceNVMe::hand("):]
        hand = hand[:hand.index("\n}\n")]
        with tempfile.TemporaryDirectory() as work:
            Path(work, "helpers.inc").write_text(f"{hand}\n}}\n{help_}\n}}\n")
            for name, check in (("a", "-fsanitize=address,undefined"), ("t", "-fsanitize=thread")):
                subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", check, "-I", work,
                                str(Path(__file__).with_name("helpers.cpp")), "-o", f"{work}/{name}"], check=True)
                print(subprocess.run([f"{work}/{name}"], check=True, timeout=60, capture_output=True, text=True).stdout, end="")
        # The memory of a request is made ready by who asks, not by the thread that would have to bring it.
        ask = driver[driver.index("IOReturn SurfaceNVMeDisk::doAsyncReadWrite"):driver.index("IOReturn SurfaceNVMeDisk::doSynchronize")]
        self.assertLess(ask.index("buffer->prepare()"), ask.index("driver->ask(r)"))
        self.assertEqual(driver.count("->prepare()"), 1)
        self.assertEqual(driver.count("->complete()"), 1)

    def test_from_here(self):
        """When the system comes from this disk, nothing waits for another one: not the disk's driver, not the ports, not the others."""
        usb, collection, desktop = ((ROOT / p).read_text() for p in ("drivers/usb/SurfaceHost.cpp", "kernel/collection.py", "installer/desktop.py"))
        words = {re.search(r'PE_parse_boot_argn\("(surface-disk-root)", &v, sizeof\(v\)\) && v == (1);', t).groups() for t in (DRIVER, usb)}
        self.assertEqual(words, {tuple(re.search(r'OWN_ARG = "([^"]+)"', desktop)[1].split("="))})
        self.assertIn('"SurfaceNVMe": "IOBSD"', collection)
        run = code(DRIVER)[code(DRIVER).index("void SurfaceNVMe::run()"):]
        self.assertIn("if (!why && !root) why = wait();", run)
        self.assertIn("board.noted = !root;", DRIVER)
        self.assertIn("if (controller == &bootController && (usable || startsFromDisk())) {", usb)
        self.assertIn("if (!powered(input) && startsFromDisk()) return false;", usb)
        self.assertLess(usb.index("if (!powered(input) && startsFromDisk())"), usb.index("state.cap = regs[0];"))
        # The last word to the disk comes after every request that is in the line.
        self.assertIn("Wait::how(!lanes.idle(), surface6::uptimeUs() - moved)", DRIVER)
        # It sleeps only when nothing is under way, and only then does it look whether the system ends.
        self.assertLess(DRIVER.index("else if (how != Wait::Sleep)"), DRIVER.index("IOLockSleepDeadline(lock, &line"))
        self.assertIn("end = closing && !line.head;", DRIVER)

    def test_tags(self):
        """The tag of the disk's table cannot be the Wi-Fi card's: each looks for a free one among 32, and these do not meet."""
        wifi = (ROOT / "drivers/wifi/WifiPrivate.h").read_text()
        self.assertIn("highest=0xfffe;", wifi)
        self.assertIn("highest-vmid<32", wifi)
        top, n = int(re.search(r"highestTag = (0x\w+)", STREAM)[1], 16), int(re.search(r"tags = (\d+)", STREAM)[1])
        self.assertLess(top, 0xfffe - 31)
        self.assertEqual(n, 32)

    def test_order(self):
        """The disk first, then the card, one at a time at the SMMU's queue; and neither waits for the other for ever."""
        start = DRIVER[DRIVER.index("bool SurfaceNVMe::start("):DRIVER.index("unsigned SurfaceNVMe::wait()")]
        self.assertLess(start.index("if (platform.find(0)) expect();"), start.index("launch<"))
        self.assertIn("evidence.read();\n        expect();", DRIVER)        # the platform's driver may have come later than this one
        # Every way out of the disk's start says that nobody has to wait any more.
        run = code(DRIVER)[code(DRIVER).index("void SurfaceNVMe::run()"):]
        self.assertLess(run.index("why = reader.run(place);"), run.index("board.over();\n    const unsigned ms"))
        self.assertIn("if (!why && !place.found) board.over();", run)
        card = WIFI[WIFI.index("bool prepareDomain("):WIFI.index("void progress(")]
        order = [card.index(w) for w in ("turnWait<3000", "turn->take()", "domain.left=", "domain.install(", "stop(8,", "turn->give(", "if (!installed) return false;")]
        self.assertEqual(order, sorted(order))
        self.assertEqual(card.count("domain.install("), 1)

    def test_addresses(self):
        """The fixed places by glymur.dtsi (pcie5, pcie_smmu, gcc) and the Surface's own tables (MCFG group 5, DSDT PCI5)."""
        area = re.findall(r"\{(0x[0-9a-f]+|ecam(?: \+ 0x100000)?), (4096), (true|false)\}", READER)
        self.assertEqual([a[0] for a in area], ["0x001c3000", "0x001ba000", "0x00162000", "0x01b40000", "ecam", "ecam + 0x100000", "0x15480000", "0x15490000"])
        self.assertEqual([a[2] for a in area], ["false"] * 4 + ["true"] * 3 + ["false"])
        self.assertIn("ecam = 0x7a0000000ULL", READER)
        self.assertIn("segment = 5, rid = 0x100;", READER)
        self.assertIn("who = 0x50000 | rid;", READER)
        self.assertTrue(all(0x00100000 <= int(a[0], 16) < 0x00100000 + 0x1f9000 for a in area[:3]))

    def test_journal(self):
        """What the driver says is what the report reads. The serial number and the partitions' own numbers are in neither."""
        table = re.search(r"enum Why : unsigned \{([^}]*)\}", STREAM)[1].split(",")
        self.assertEqual(len(report.DISK_TABLE), len(table))
        self.assertEqual(report.decode("Surface M61 diskmap why=4 old=0 branches=1 phase=0 syncs=0 cause=0 events=0 kind=0 flags=0 ours=0")[1]["table"], "entry-not-as-expected")
        why = re.search(r"enum Why : unsigned \{([^}]*)\}", READER)[1].replace("\n", " ").split(",")
        self.assertEqual(len(report.DISK_WHY), len(why) - 1 + 5)
        self.assertEqual(why[-1].strip(), "Reasons")
        self.assertEqual(len(report.DISK_PLACE), 1 + int(re.findall(r"place = (\d+);", code(READER))[-1]))
        word = lambda t, n: [int.from_bytes(t.ljust(4 * n).encode()[4 * i:4 * i + 4], "big") for i in range(n)]
        names = report.FIELDS["diskid"].split()
        values = [f"{n}={v:x}" for n, v in zip(names, word("MZ9L8512HFLU-00BMV-SAMSUNG", 10) + word("NXA74M0Q", 2))]
        tag, row = report.decode("Surface M61 diskid " + " ".join(values) + " spaces=1 sectors=1000215216 bytes=512")
        self.assertEqual((tag, row["model"], row["firmware"], row["gb"]), ("diskid", "MZ9L8512HFLU-00BMV-SAMSUNG", "NXA74M0Q", 512.1))
        self.assertEqual(report.decode("Surface M61 diskend why=18 place=7 answers=0 answer=0 slowest=0 stopped=2 holds=0 ms=2007 at=9500")[1]["reason"], "no-answer")
        self.assertEqual(report.decode("Surface M61 diskend why=27 place=3 answers=0 answer=0 slowest=0 stopped=0 holds=0 ms=0 at=1")[1]["reason"], "last-start-ended-here")
        self.assertEqual(report.decode("Surface M61 diskown why=0 parts=3 root=1")[1]["written"], "ours")
        self.assertEqual(report.decode("Surface M61 diskio reads=1 kib=2 writes=3 wrote=4 flushes=5 errors=0 refused=0 again=0 slowest=9 lanes=42 deepest=12 handed=7 why=0 at=1")[1]["handed"], 7)
        new = report.decode("Surface M61 diskio reads=1 kib=2 writes=3 wrote=4 flushes=5 errors=0 refused=0 again=0 slowest=9 lanes=42 deepest=12 handed=7 why=0 at=1 frees=8 freed=900 kept=3")[1]
        self.assertEqual((new["frees"], new["freed"], new["kept"]), (8, 900, 3))
        six = report.decode("Surface M61 diskio reads=1 kib=2 writes=3 wrote=4 flushes=5 errors=0 refused=0 again=0 slowest=9 lanes=15 deepest=12 why=0 at=1")[1]
        self.assertEqual((six["lanes"], "handed" in six), (15, False))
        # As it was before 27.3-0.2.5, with one command at a time.
        old = report.decode("Surface M61 diskio reads=1 kib=2 writes=3 wrote=4 flushes=5 errors=0 refused=0 again=0 slowest=9 why=0 at=1")[1]
        self.assertEqual((old["wrote"], "lanes" in old), (4, False))
        own = re.search(r"enum Own : unsigned \{([^}]*)\}", READER)[1].split(",")
        self.assertEqual(len(report.DISK_OWN), len(own))
        self.assertEqual(len(report.DISK_TYPE), 10)
        self.assertEqual(report.decode("Surface M61 diskpart n=3 type=3 first=567296 sectors=996432705")[1]["name"], "windows-data")
        for bad in ("diskend why=29 place=0 answers=0 answer=0 slowest=0 stopped=0 holds=0 ms=0 at=1", "diskpart n=0 type=1 first=1 sectors=1",
                    "diskpart n=1 type=10 first=1 sectors=1", "diskown why=5 parts=0 root=0", "diskown why=1 parts=3 root=0", "diskown why=0 parts=2 root=1", "diskid " + " ".join(values).replace("m0=4d5a394c", "m0=1") + " spaces=1 sectors=1 bytes=512"):
            self.assertIsNone(report.decode("Surface M61 " + bad), bad)
        lines = [dict(bootUUID="A", eventMessage="Surface M61 " + t) for t in
                 ("disk found=1 segment=5 rid=100 id=a80d144d klass=10802 cmd=6 portid=12017cb portcmd=7 buses=10100",
                  "diskpart n=1 type=1 first=2048 sectors=532480", "diskpart n=2 type=2 first=534528 sectors=32768")]
        got, = report.summaries(lines)
        self.assertEqual([p["name"] for p in got["partitions"]], ["efi-system", "microsoft-reserved"])
        # Identify has the serial number in the bytes 4 to 23; the reader takes 24 to 71 and 516.
        self.assertEqual(sorted(set(re.findall(r"p\[(\d+) \+ i\]", READER))), ["24", "64"])


if __name__ == "__main__":
    unittest.main()
