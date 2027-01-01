# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.6. Our own partitions: the same types in every place that has them, and the installer on disk images of this Mac."""
import hashlib
import io
import os
from pathlib import Path
import plistlib
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from uuid import UUID, uuid4

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "installer"), str(Path(__file__).resolve().parent)]
import images
import disk_layout as layout
import internal_image as image

INSTALL = ROOT / "installer/internal/install.c"
WINDOWS = UUID("EBD0A0A2-B9E5-4433-87C0-68B6B72699C7")


class Layout(unittest.TestCase):
    def test_types(self):
        """The driver, the loader and the installer know our partitions by the same three types, the copies by a fourth."""
        types = {name: kind for name, kind, _ in layout.OWN}
        disk = (ROOT / "drivers/storage/NvmeDisk.h").read_text()
        rows = re.findall(r"\{(0x[0-9a-f]+)ULL, (0x[0-9a-f]+)ULL\}, +// (\d) ", disk)
        known = {int(n): UUID(bytes_le=struct.pack("<QQ", int(a, 16), int(b, 16))) for a, b, n in rows}
        self.assertEqual({k: known[k] for k in (6, 7, 9)}, {6: types["system"], 7: types["isc"], 9: types["boot"]})
        self.assertIn("types[DiskOwn::most] = {9, 7, 6};", disk)
        a, b, c, rest = re.search(r"SURFACE_OWN_TYPE \{ (\w+), (\w+), (\w+), \{ ([^}]*) \} \}", (ROOT / "boot/OwnPartition.h").read_text()).groups()
        self.assertEqual(UUID(bytes=struct.pack(">IHH", int(a, 16), int(b, 16), int(c, 16)) + bytes(int(x, 16) for x in rest.split(","))), types["boot"])
        text = INSTALL.read_text()
        self.assertEqual(UUID(re.search(r'#define PAYLOAD "([^"]+)"', text)[1]), layout.PAYLOAD)
        self.assertEqual([UUID(u) for u in re.findall(r'"([0-9A-F-]{36})"', text)[1:]], [types[n] for n in ("boot", "isc", "system")])
        self.assertEqual(re.findall(r'names\[Parts\] = \{"(\w+)", "(\w+)", "(\w+)"\}', text), [("boot", "isc", "system")])
        self.assertEqual(len({*types.values(), layout.PAYLOAD, WINDOWS}), 5)
        # The copy on the external disk must not be taken for the real one, by nobody.
        self.assertNotIn(layout.PAYLOAD, types.values())

    def test_windows(self):
        """The script for Windows makes the same partitions in the same order, and touches nothing but C: and the room behind it."""
        folder = ROOT / "installer/internal/windows"
        text = (folder / "partitions.ps1").read_text()
        rows = re.findall(r"@\{ Name = '(\w+)'; +MiB = (\d+); +Type = '\{([0-9a-f-]+)\}' \}", text)
        self.assertEqual([(UUID(u), int(m)) for _, m, u in rows], [(kind, mib) for _, kind, mib in layout.OWN])
        code = "\n".join(line.split("#")[0] for line in text.splitlines())
        verbs = set(re.findall(r"\b((?:Resize|New|Remove|Set|Clear|Format|Initialize|Add|Convert|Disable)-(?!Table)[A-Z]\w+)", code))
        self.assertEqual(verbs, {"Resize-Partition", "New-Partition"})
        # Everything that ends it without a change comes before the first change.
        first = code.index("Resize-Partition -DriveLetter C")
        for word in ("BusType -ne 'NVMe'", "already.", "is encrypted", "no smaller than", "-cne 'YES'"):
            self.assertLess(code.index(word), first)
        self.assertGreater(code.index("New-Partition"), first)
        menu = (folder / "next-start-menu.ps1").read_text()
        name = re.search(r'SURFACE_START_NAME +L"([^"]+)"', (ROOT / "boot/OwnStart.h").read_text())[1]
        self.assertIn(f"$_ -match '{name}'", menu)
        self.assertEqual(re.findall(r"bcdedit /(\w+) '?(\S+?)'? ", menu), [("enum", "firmware"), ("set", "{fwbootmgr}")])
        self.assertNotIn("displayorder ", "\n".join(line.split("#")[0] for line in menu.splitlines()))
        for file in folder.glob("*.cmd"):
            self.assertIn(f"%~dp0{file.stem}.ps1", file.read_text())
            self.assertTrue(file.with_suffix(".ps1").exists())
            self.assertEqual(file.read_bytes().count(b"\n"), file.read_bytes().count(b"\r\n"))

    def test_menu(self):
        """The firmware's own order is nobody's but the user's: no loader of ours names it."""
        for name in ("OwnStart.h", "OwnPartition.h", "TrialStart.h"):
            code = re.sub(r"//.*", "", (ROOT / "boot" / name).read_text())
            self.assertNotIn("BootOrder", code)
        self.assertEqual(re.findall(r'SetVariable \((L"\w+"|\w+),', re.sub(r"//.*", "", (ROOT / "boot/OwnStart.h").read_text())), ["Name", 'L"BootNext"'])

    def test_loader_stays(self):
        """No image is ever unloaded: what it has registered with the firmware would be called where nothing is any more."""
        added = [line[1:] for f in (ROOT / "boot/patches").rglob("*.patch") for line in f.read_text().splitlines() if line.startswith("+")]
        self.assertFalse([line for line in added if re.search(r"gBS->UnloadImage", line)])
        self.assertTrue([line for line in added if "UninstallMultipleProtocolInterfaces (Handles[Index], &gUniXNULoaderProtocolGuid" in line])

    def test_tables(self):
        rows = [layout.entry(layout.BOOT, 2048, 4095, "x"), layout.entry(WINDOWS, 4096, 90000, "Basic data partition")]
        head, tail = layout.tables(rows, 100000)
        disk = bytearray(head + bytes(100000 * 512 - len(head) - len(tail)) + tail)
        found = layout.read(io.BytesIO(disk), 100000)
        self.assertEqual([(n, k, a, b, t) for n, k, _, a, b, t in found], [(1, layout.BOOT, 2048, 4095, "x"), (2, WINDOWS, 4096, 90000, "Basic data partition")])
        for at in (512 + 8, 512 + 72, 1024 + 5, 1024 + 128 * 100):
            bad = bytearray(disk)
            bad[at] ^= 1
            with self.assertRaises(ValueError):
                layout.read(io.BytesIO(bad), 100000)
        with self.assertRaises(ValueError):
            layout.read(io.BytesIO(disk), 100001)


class Order(unittest.TestCase):
    def test_reads_back(self):
        """Every part is read back from the disk after the disk has said that it has it, the start partition last of all."""
        text = INSTALL.read_text()
        main = text[text.index("int main("):]
        order = [main.index(w) for w in ("all_of(out[Boot], true, 0, 1 << 20", "for (int i = System; i >= Boot; --i)", 'pass(in[i], out[i], (unsigned)i, "written");',
                                         "settle(out[i], names[i]);", 'pass(out[i], -1, (unsigned)i, "checked");', "close(out[i])", "PASS")]
        self.assertEqual(order, sorted(order))


class Install(unittest.TestCase):
    """The program with small parts, on two disk images: what it must not write to is a partition of Windows between ours."""
    SIZES = {"boot": 6, "isc": 9, "system": 21}         # MiB

    @classmethod
    def setUpClass(cls):
        cls.room = tempfile.TemporaryDirectory()
        cls.tool = Path(cls.room.name) / "install"
        subprocess.run(["clang", "-std=c17", "-O1", "-Wall", "-Wextra", "-Werror", '-DTARGET="IOHDIXHDDriveOutKernel"', str(INSTALL),
                        "-framework", "IOKit", "-framework", "CoreFoundation", "-o", str(cls.tool)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.room.cleanup()

    def image(self, name, rows, content):
        """ROWS: (type, name, MiB); one after the other with a gap of a MiB."""
        path, first, table, places = Path(self.room.name) / name, 2048, [], []
        for kind, label, mib in rows:
            table.append(layout.entry(kind, first, first + mib * 2048 - 1, label))
            places.append((first * 512, mib << 20))
            first += (mib + 1) * 2048
        head, tail = layout.tables(table, first + 2048)
        with path.open("wb") as f:
            f.truncate((first + 2048) * 512)
            f.write(head)
            for (at, size), data in zip(places, content):
                f.seek(at)
                f.write(data[:size])
            f.seek((first + 2048) * 512 - len(tail))
            f.write(tail)
        return path, places

    def replace(self, path, content):
        """Other contents of the source while it is attached, by its device."""
        whole = self.attached[str(path)]
        for n, data in enumerate(content, 1):
            with open(f"/dev/r{whole[5:]}s{n}", "r+b", buffering=0) as f:
                f.write(data[:1 << 20])

    def attach(self, path):
        info = plistlib.loads(subprocess.run(["hdiutil", "attach", "-nomount", "-noverify", "-plist", "-imagekey", "diskimage-class=CRawDiskImage", str(path)],
                                             check=True, capture_output=True).stdout)
        whole, = (e["dev-entry"] for e in info["system-entities"] if e.get("content-hint") == "GUID_partition_scheme")
        self.addCleanup(subprocess.run, ["hdiutil", "detach", "-force", whole], capture_output=True)
        self.attached = dict(getattr(self, "attached", {}), **{str(path): whole})
        return whole

    def run_it(self, *words):
        done = subprocess.run([str(self.tool), *map(str, words)], capture_output=True, text=True, timeout=60)
        return done.returncode, done.stdout + done.stderr

    def test_copies(self):
        images.alone(self)
        parts = {name: os.urandom((mib << 20) - 4096) for name, mib in self.SIZES.items()}
        # The two containers begin with how large they are.
        head = lambda size: bytes(32) + b"NXSB" + struct.pack("<IQ", 4096, size // 4096)
        for name in ("isc", "system"):
            parts[name] = head(len(parts[name])) + parts[name][48:]
        # The second and the fourth piece of the system are zeros, and on the external disk there is something else in their place.
        whole, piece = parts["system"], 4 << 20
        parts["system"] = whole[:piece] + bytes(piece) + whole[2 * piece:3 * piece] + bytes(piece) + whole[4 * piece:]
        sums = Path(self.room.name) / "sums"
        sums.write_text("".join(image.describe(n, io.BytesIO(d), 0, len(d)) for n, d in parts.items()))
        self.assertEqual([(x.split()[0], x.split()[2], x.split()[3]) for x in sums.read_text().splitlines()],
                         [(n, hashlib.sha256(d).hexdigest(), m) for (n, d), m in zip(parts.items(), ("c0", "e0", "ac"))])
        source, _ = self.image("source.img", [(layout.PAYLOAD, layout.payload_name(n), mib) for n, mib in self.SIZES.items()], [parts["boot"], parts["isc"], whole])
        types = {name: kind for name, kind, _ in layout.OWN}
        old = [os.urandom(4 << 20) for _ in range(5)]
        rows = [(WINDOWS, "Basic data partition", 5), (types["boot"], "", 6), (types["isc"], "", 9), (types["system"], "", 24), (WINDOWS, "Basic data partition", 5)]
        target, places = self.image("target.img", rows, old)
        self.attach(source)
        # Without partitions of ours it ends there.
        code, said = self.run_it(sums)
        self.assertEqual(code, 1, said)
        self.assertIn("no partition on the internal disk for: boot", said)
        self.attach(target)
        before = target.read_bytes()
        code, said = self.run_it(sums)
        self.assertEqual(code, 0, said)
        self.assertIn("Nothing was written", said)
        self.assertEqual(target.read_bytes(), before)
        # The wrong source: noticed, and there is nothing to start on the internal disk.
        wrong = Path(self.room.name) / "wrong"
        wrong.write_text(sums.read_text().replace("system ", "system ", 1).replace(hashlib.sha256(parts["system"]).hexdigest(), "0" * 64))
        code, said = self.run_it(wrong, "--write")
        self.assertEqual(code, 1, said)
        self.assertIn("the source is not what was prepared: system", said)
        now = target.read_bytes()
        self.assertEqual(now[places[1][0]:places[1][0] + (1 << 20)], bytes(1 << 20))
        for bad in (sums.read_text().replace("ac\n", "a\n"), sums.read_text().replace("ac\n", "acac\n"), sums.read_text().replace("ac\n", "ax\n"),
                    "".join(sums.read_text().splitlines(True)[:2]), sums.read_text() * 2):
            wrong.write_text(bad)
            self.assertEqual(self.run_it(wrong)[0], 1)
        # A container that is larger than its place is noticed before anything is written.
        large = dict(parts, system=head(len(parts["system"]) + 4096) + parts["system"][48:])
        self.replace(source, [parts["boot"], parts["isc"], large["system"]])
        wrong.write_text("".join(image.describe(n, io.BytesIO(d), 0, len(d)) for n, d in large.items()))
        now = target.read_bytes()
        code, said = self.run_it(wrong, "--write")
        self.assertEqual(code, 1, said)
        self.assertIn("the container does not fit its partition: system", said)
        self.assertEqual(target.read_bytes(), now)
        self.replace(source, [parts["boot"], parts["isc"], whole])
        code, said = self.run_it(sums, "--write")
        self.assertEqual(code, 0, said)
        self.assertIn("PASS", said)
        now = target.read_bytes()
        for (at, _), name in zip(places[1:4], ("boot", "isc", "system")):
            self.assertTrue(now[at:at + len(parts[name])] == parts[name], name)
        # Everything else is as it was, to the byte.
        at = 0
        for start, length in [(a, len(parts[n])) for (a, _), n in zip(places[1:4], ("boot", "isc", "system"))]:
            self.assertTrue(now[at:start] == before[at:start], at)
            at = start + length
        self.assertTrue(now[at:] == before[at:], at)


if __name__ == "__main__":
    unittest.main()
