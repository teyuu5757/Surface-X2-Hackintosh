# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.6. installer/apfs_ids.py on small containers that this Mac's own APFS has made, and checks again afterwards."""
import hashlib
import io
from pathlib import Path
import plistlib
import subprocess as sp
import sys
import tempfile
import unittest
from uuid import UUID, uuid4

sys.path[:0] = [str(Path(__file__).resolve().parents[2] / "installer"), str(Path(__file__).resolve().parent)]
import apfs_ids
import disk_layout as layout
import images


def run(*words, **more):
    return sp.run([str(w) for w in words], check=True, capture_output=True, **more).stdout


class Ids(unittest.TestCase):
    def setUp(self):
        images.alone(self)
        self.room = tempfile.TemporaryDirectory()
        self.addCleanup(self.room.cleanup)
        self.disk = Path(self.room.name) / "disk.img"
        total = 1700 * 2048           # APFS wants 512 MiB for each volume; the file has holes
        # Not of APFS' type yet: "createContainer" refuses a partition that has it already ("in use"), and gives it that type itself.
        head, tail = layout.tables([layout.entry(UUID("EBD0A0A2-B9E5-4433-87C0-68B6B72699C7"), 2048, total - 2049, "x")], total)
        with self.disk.open("wb") as f:
            f.truncate(total * 512)
            f.write(head)
            f.seek(total * 512 - len(tail))
            f.write(tail)
        self.at = 2048 * 512

    def sum(self):
        total = hashlib.sha256()
        with self.disk.open("rb") as f:
            while piece := f.read(8 << 20):
                total.update(piece)
        return total.digest()

    def attach(self):
        info = plistlib.loads(run("hdiutil", "attach", "-nomount", "-noverify", "-plist", "-imagekey", "diskimage-class=CRawDiskImage", self.disk))
        self.whole, = (e["dev-entry"][5:] for e in info["system-entities"] if e.get("content-hint") == "GUID_partition_scheme")
        self.addCleanup(self.detach)

    def detach(self):
        if self.whole:
            sp.run(["hdiutil", "detach", "-force", "/dev/" + self.whole], capture_output=True)
            self.whole = None

    def seen(self):
        for c in plistlib.loads(run("diskutil", "apfs", "list", "-plist"))["Containers"]:
            if any(p["DeviceIdentifier"] == self.whole + "s1" for p in c["PhysicalStores"]):
                return c
        self.fail("no container")

    def make(self, *volumes):
        """VOLUMES: (name, role or None)"""
        self.attach()
        run("diskutil", "apfs", "createContainer", f"/dev/{self.whole}s1")
        device = self.seen()["ContainerReference"]
        for name, role in volumes:
            run("diskutil", "apfs", "addVolume", device, "APFS", name, "-nomount", *(["-role", role] if role else []))

    def test_new_identities(self):
        self.make(("One", None), ("Two", "D"), ("Three", None))
        one = next(v for v in self.seen()["Volumes"] if v["Name"] == "One")["DeviceIdentifier"]
        place = Path(self.room.name) / "mount"
        place.mkdir()
        run("diskutil", "mount", "nobrowse", "-mountPoint", place, one)
        (place / "file").write_bytes(bytes(range(256)) * 4000)
        run("diskutil", "unmount", one)
        before = self.seen()
        self.detach()
        with self.disk.open("r+b") as f:
            container = apfs_ids.Container(f, self.at)
            self.assertEqual(str(container.uuid).upper(), before["APFSContainerUUID"])
            self.assertEqual({str(UUID(bytes=b[240:256])).upper() for _, b, _ in container.volumes}, {v["APFSVolumeUUID"] for v in before["Volumes"]})
            new = container.rename()
            again = apfs_ids.Container(f, self.at)
            self.assertEqual(again.uuid, new[container.uuid])
        self.attach()
        after = self.seen()
        names = {str(a).upper(): str(b).upper() for a, b in new.items()}
        self.assertEqual(after["APFSContainerUUID"], names[before["APFSContainerUUID"]])
        self.assertEqual({v["Name"]: v["APFSVolumeUUID"] for v in after["Volumes"]}, {v["Name"]: names[v["APFSVolumeUUID"]] for v in before["Volumes"]})
        run("/sbin/fsck_apfs", "-n", f"/dev/r{self.whole}s1")
        one = next(v for v in after["Volumes"] if v["Name"] == "One")["DeviceIdentifier"]
        run("diskutil", "mount", "readOnly", "nobrowse", "-mountPoint", place, one)
        try:
            self.assertEqual((place / "file").read_bytes(), bytes(range(256)) * 4000)
        finally:
            run("diskutil", "unmount", one)

    def test_refuses_encrypted(self):
        """The container's flags say it first (software encryption), then the volume's."""
        self.make(("One", None))
        run("diskutil", "apfs", "addVolume", self.seen()["ContainerReference"], "APFS", "Secret", "-nomount", "-stdinpassphrase", input=b"only-for-this-test")
        self.detach()
        kept = self.sum()
        with self.disk.open("r+b") as f, self.assertRaisesRegex(ValueError, "of another kind"):
            apfs_ids.Container(f, self.at).rename()
        self.assertEqual(self.sum(), kept)

    def test_refuses_damage(self):
        self.make(("One", None))
        self.detach()
        with self.disk.open("r+b") as f:
            place, block, _ = apfs_ids.Container(f, self.at).volumes[0]
            f.seek(self.at + place * apfs_ids.BLOCK + 300)
            f.write(bytes([block[300] ^ 1]))
            f.flush()
            with self.assertRaisesRegex(ValueError, "damaged"):
                apfs_ids.Container(f, self.at)
        with self.assertRaises(ValueError):
            apfs_ids.Container(io.BytesIO(bytes(1 << 20)), 0)

    def test_cipher(self):
        """AES-XTS with units of 512 bytes, counted from the start of the container: there and back, and never the same in two places."""
        key, data = uuid4().bytes, bytes(range(256)) * 16
        there = apfs_ids.xts(key, data, 77, True)
        self.assertEqual(apfs_ids.xts(key, there, 77, False), data)
        self.assertEqual(len({there[i:i + 512] for i in range(0, 4096, 512)}), 8)
        self.assertNotEqual(there, apfs_ids.xts(key, data, 78, True))


if __name__ == "__main__":
    unittest.main()
