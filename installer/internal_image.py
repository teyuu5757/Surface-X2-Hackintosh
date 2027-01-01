#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.6. From a disk with the prepared macOS: an image of the partitions for the internal disk, with identities of its own.

  [sudo] internal_image.py copy SOURCE FOLDER     SOURCE: /dev/diskN, or a file that is a whole disk. It is only read; a device needs root.
  internal_image.py finish FOLDER                 the rest, which can be done again from the copy

The internal disk gets the same system as the external one, and both can be in the machine at once. Two containers with the same
identity would be taken for one another, so the copy gets new ones (apfs_ids.py), the folders that carry the volume group's name are
renamed, and the container grows to its new place. The folder has copied.img and copied.json from the first step, and internal.img and
ids.json from the second."""
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import stat
import subprocess as sp
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apfs_ids
import disk_layout as layout

PIECE = 8 << 20


def plist(*command):
    return plistlib.loads(sp.run(command, check=True, capture_output=True).stdout)


def run(*command):
    done = sp.run(command, capture_output=True, text=True)
    if done.returncode:
        raise RuntimeError(f"{command[0]}: {done.returncode} {done.stdout} {done.stderr}")
    return done.stdout


def unmount(disk):
    """Everything on a disk. Spotlight may still be at a volume that has just appeared."""
    for i in range(20):
        done = sp.run(["diskutil", "unmountDisk", str(disk)], capture_output=True, text=True)
        if not done.returncode:
            return
        time.sleep(1)
    raise RuntimeError(done.stdout + done.stderr)


def one(found):
    result, = found
    return result


def copy(source, target, at, to, size):
    """SIZE bytes, without the pieces that are all zero: they are zero in a new file. Returns the sum of what was read."""
    digest, zero, begin = hashlib.sha256(), bytes(PIECE), time.monotonic()
    source.seek(at)
    for done in range(0, size, PIECE):
        n = min(PIECE, size - done)
        data = source.read(n)
        if len(data) != n:
            raise OSError("the source ends too early")
        digest.update(data)
        if data != zero[:n]:
            target.seek(to + done)
            target.write(data)
        if not done >> 23 & 1023:
            print(f"  {done >> 30} of {size >> 30} GiB, {time.monotonic() - begin:.0f} s", flush=True)
    return digest.hexdigest()


def check(target, to, size, wanted):
    target.flush()
    digest = hashlib.sha256()
    target.seek(to)
    for done in range(0, size, PIECE):
        digest.update(target.read(min(PIECE, size - done)))
    if digest.hexdigest() != wanted:
        raise ValueError("the copy differs from the source")


def containers(whole):
    """By number of the partition: identity and volumes, as macOS sees them now."""
    found = {}
    for c in plist("diskutil", "apfs", "list", "-plist")["Containers"]:
        for store in c.get("PhysicalStores", ()):       # none while another image is just being taken away
            m = re.fullmatch(whole + r"s(\d+)", store["DeviceIdentifier"])
            if m:
                found[int(m[1])] = c
    return found


def volume(container, role):
    return one(v for v in container["Volumes"] if v["Roles"] == [role])


def group(container):
    for c in plist("diskutil", "apfs", "listVolumeGroups", "-plist")["Containers"]:
        if c["ContainerReference"] == container["ContainerReference"]:
            return one(c["VolumeGroups"])["APFSVolumeGroupUUID"]
    raise ValueError("no volume group")


def rename(device, old, new):
    """The folders that carry the name of the volume group."""
    place = Path(tempfile.mkdtemp())
    run("diskutil", "mount", "nobrowse", "-mountOptions", "noowners", "-mountPoint", str(place), device)
    try:
        if (place / old).is_dir():
            os.rename(place / old, place / new)
        return sorted(p.name for p in place.iterdir() if re.fullmatch(r"[0-9A-F-]{36}", p.name))
    finally:
        run("diskutil", "unmount", device)
        place.rmdir()


def attach(image):
    info = plist("hdiutil", "attach", "-nomount", "-noverify", "-plist", "-imagekey", "diskimage-class=CRawDiskImage", str(image))
    return one(e["dev-entry"] for e in info["system-entities"] if e.get("content-hint") == "GUID_partition_scheme")[5:]


def write(path, content):
    path.write_text(json.dumps(content, indent=1) + "\n")
    path.chmod(0o600)


def fill(source, image):
    """The image with the two containers as they are on the source. Returns their sums."""
    device = not stat.S_ISREG(os.stat(source).st_mode)
    if device:
        if not re.fullmatch(r"/dev/disk\d+", str(source)):
            raise SystemExit("a whole disk, please")
        unmount(source)
        source = Path(str(source).replace("/dev/disk", "/dev/rdisk"))
    with open(source, "rb", buffering=0) as disk:
        there = {p[1]: p for p in layout.read(disk) if p[1] in (layout.ISC, layout.APFS)}
        # Our partitions one after the other from 1 MiB on, as they will be on the internal disk but for where they begin.
        first, rows, places = 2048, [], {}
        for name, kind, mib in layout.OWN:
            sectors = mib * 2048
            rows.append(layout.entry(kind, first, first + sectors - 1, layout.payload_name(name)))
            places[name] = first * 512, sectors * 512
            first += sectors
        total = first + 2048
        head, tail = layout.tables(rows, total)
        sums = {}
        with open(image, "w+b") as out:
            out.truncate(total * 512)
            out.write(head)
            out.seek(total * 512 - len(tail))
            out.write(tail)
            for name, kind in (("isc", layout.ISC), ("system", layout.APFS)):
                _, _, _, low, high, _ = there[kind]
                size = (high - low + 1) * 512
                if size > places[name][1]:
                    raise ValueError(f"{name} is larger than its place")
                print(f"{name}: {size >> 20} MiB", flush=True)
                sums[name] = copy(disk, out, low * 512, places[name][0], size)
                check(out, places[name][0], size, sums[name])
    return sums


def fat(file, mib, label, folders):
    """A FAT32 volume of MIB in a new FILE, without a table of partitions. FOLDERS: (what, where in it)."""
    with open(file, "xb") as out:
        out.truncate(mib * layout.MIB)
    info = plist("hdiutil", "attach", "-nomount", "-noverify", "-plist", "-imagekey", "diskimage-class=CRawDiskImage", str(file))
    disk = one(e["dev-entry"] for e in info["system-entities"])
    place = Path(tempfile.mkdtemp())
    try:
        run("/sbin/newfs_msdos", "-F", "32", "-v", label, disk.replace("/dev/disk", "/dev/rdisk"))
        run("diskutil", "mount", "nobrowse", "-mountPoint", str(place), disk)
        try:
            for source, target in folders:
                source = Path(source)
                for f in [source] if source.is_file() else sorted(source.rglob("*")):
                    to = place / target if source.is_file() else place / target / f.relative_to(source)
                    if f.is_file():
                        to.parent.mkdir(parents=True, exist_ok=True)
                        shutil.copyfile(f, to)      # only what is in it: no attributes, which would become files of their own
                        if f.read_bytes() != to.read_bytes():
                            raise OSError(f"{target} was not written")
            for extra in (".fseventsd", ".Spotlight-V100", ".Trashes"):
                shutil.rmtree(place / extra, ignore_errors=True)
        finally:
            run("diskutil", "unmount", disk)
    finally:
        sp.run(["hdiutil", "detach", disk], capture_output=True)
        place.rmdir()


def describe(name, stream, at, size):
    """The line that installer/internal/install.c wants for a part of a disk: name, bytes, SHA-256, the map of what is not only zeros."""
    digest, step, bits = hashlib.sha256(), 4 << 20, []
    zero = bytes(step)
    stream.seek(at)
    for done in range(0, size, step):
        n = min(step, size - done)
        data = stream.read(n)
        if len(data) != n:
            raise OSError("the part ends too early")
        digest.update(data)
        bits.append("0" if data == zero[:n] else "1")
    bits = "".join(bits).ljust((len(bits) + 7) // 8 * 8, "0")
    return f"{name} {size} {digest.hexdigest()} " + "".join(f"{int(bits[i:i + 8], 2):02x}" for i in range(0, len(bits), 8)) + "\n"


def step_copy(source, folder):
    plain, copied = folder / "copied.img", folder / "copied.json"
    if not folder.is_dir() or plain.exists() or copied.exists():
        raise SystemExit("an empty folder, please")
    write(copied, fill(source, plain))
    if "SUDO_UID" in os.environ:
        for path in (plain, copied):
            os.chown(path, int(os.environ["SUDO_UID"]), int(os.environ["SUDO_GID"]))
    print("PASS the copy is the same as its source", flush=True)


def step_finish(folder):
    plain, copied, image, done = (folder / name for name in ("copied.img", "copied.json", "internal.img", "ids.json"))
    sums = json.loads(copied.read_text())
    # A clone takes no room, and the plain copy stays as it is.
    for old in (image, done):
        old.unlink(missing_ok=True)
    run("/bin/cp", "-c", str(plain), str(image))
    with open(image, "r+b") as stream:
        new = {}
        for _, kind, _, first, _, _ in layout.read(stream):
            if kind in (layout.ISC, layout.APFS):
                new.update(apfs_ids.Container(stream, first * 512).rename())
    whole = attach(image)
    try:
        now = containers(whole)
        seen = {c["APFSContainerUUID"] for c in now.values()} | {v["APFSVolumeUUID"] for c in now.values() for v in c["Volumes"]}
        here = group(now[3])
        if not seen | {here} == {str(u).upper() for u in new.values()}:
            raise ValueError("macOS sees other identities than were given")
        old = one(str(a).upper() for a, b in new.items() if str(b).upper() == here)
        names = [rename(volume(now[3], role)["DeviceIdentifier"], old, here) for role in ("Preboot", "Recovery")]
        names.append(rename(volume(now[2], "Preboot")["DeviceIdentifier"], old, here))
        if any(here not in n or old in n for n in names):
            raise ValueError(f"the volume group's folders: {names}")
        # Exactly as large as its place on the internal disk. "0", all there is, also took the room behind the partition in the image:
        # the container was 1 MiB larger than the partition on the Surface, and macOS did not open it there (27.3-0.1.6).
        want = dict((name, mib * layout.MIB) for name, _, mib in layout.OWN)["system"]
        run("diskutil", "apfs", "resizeContainer", whole + "s3", f"{want}b")
        unmount(whole)
        size = containers(whole)[3]["CapacityCeiling"]
        with open(image, "rb") as stream:
            _, _, _, low, high, _ = layout.read(stream)[2]
        if not size == want == (high - low + 1) * 512:
            raise ValueError(f"container {size}, partition {(high - low + 1) * 512}, wanted {want}")
        for n in (2, 3):
            print(run("/sbin/fsck_apfs", "-n", "-q", f"/dev/r{whole}s{n}").strip(), flush=True)
        ids = dict(root=volume(now[3], "System")["APFSVolumeUUID"], boot=here, data=volume(now[3], "Data")["APFSVolumeUUID"],
                   system=now[3]["APFSContainerUUID"], isc=now[2]["APFSContainerUUID"], size=size, was=old, sums=sums)
    finally:
        sp.run(["hdiutil", "detach", "/dev/" + whole], capture_output=True)
    write(done, ids)
    print(f"PASS new identities, {size >> 30} GiB", flush=True)


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "copy":
        step_copy(Path(sys.argv[2]), Path(sys.argv[3]))
    elif len(sys.argv) == 3 and sys.argv[1] == "finish":
        step_finish(Path(sys.argv[2]))
    else:
        raise SystemExit(__doc__)
