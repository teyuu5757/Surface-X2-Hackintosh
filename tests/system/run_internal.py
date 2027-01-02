#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.6. The way of the system to the internal disk, in the emulator, with the driver and the programs that the Surface gets.

  run_internal.py prepare WORK SYSTEM IMAGE   WORK gets two disks. usb.img is like the external one: the system of SYSTEM (a whole disk),
                                              the present start files and the three parts from IMAGE (installer/internal_image.py).
                                              nvme.img is as large as the Surface's internal disk, with Windows' partitions and our empty ones.
                                              The part with the system is only its first 1.5 GiB: enough for the installer, and the
                                              emulator copies 25 MB a second.
  run_internal.py installed WORK SYSTEM IMAGE nvme.img alone, with everything in its place as the installer leaves it, for boot
  run_internal.py install WORK                starts from the first; a service runs the installer there. Then everything is compared.
  run_internal.py files WORK USB-ESP OWN-ESP  exactly these start files (folders) on the two disks. Before start files go to the Surface: this, with
                                              the very files, and then menus. The kernel in them stops early here, for want of the Surface's
                                              hardware, but it has to run: a start partition that crashed in the firmware went there twice.
  run_internal.py menus WORK                  what the firmware and the menus do: from the external disk to the internal one, to "Windows",
                                              and without the external disk back to the menu, start after start
  run_internal.py trial WORK IMAGE            27.3-0.7.0: IMAGE, a start partition with a version on trial (installer/start_update.py --trial), on the
                                              internal disk. The first start takes the new version, the second the one before; and a new version
                                              whose kernel is damaged ends by itself and is not started again
  run_internal.py boot WORK                   macOS from the internal disk alone, up to its desktop. A service there writes a file and
                                              switches the machine off; then the file system is checked and the file is looked at
  run_internal.py off WORK HOW                27.3-0.1.7: what is on that disk starts and ends itself. HOW: halt (the machine's firmware has to do it),
                                              restart (the old way), fault and return (the firmware's call crashes, or comes back: off all the same).
                                              empty: the kernel ends the system by itself, as with an empty battery (platform/EndNow.h), while a
                                              program still writes; then the file system has to be clean.
                                              load: 27.3-0.2.5, six programs write at once, all is read back from the disk and compared, and then as
                                              with empty.
                                              crash: 27.3-0.7.4, a program asks the kernel to crash; its last words have to be on the start partition,
                                              and nothing else there may be different. "crash driver": a driver's thread does, with the interrupts off;
                                              "crash stuck": and no other processor answers any more.
                                              "crash trip": the last words themselves crash the first time, as on the Surface with 27.3-1.1.14.
                                              memory: 27.3-0.8.1, a program takes 6 GB, reads back what it wrote, and the system has
                                              to be alive afterwards. "memory old": the swap files where they were
                                              before, to see it stand still.
                                              compress: the same with 16 GB that compress well, more than there is: the system has
                                              to compress pages and restore them. Little or nothing is swapped.
                                              pages: for a change of the kernel's pages, diagnostics/pages.sh with its programs. With SURFACE_PAGES=4
                                              in the environment, here and for scripts/release/virt.sh, pages have 4 KB instead of 16.
                                              back: what a version on trial with pages of 16 KB leaves behind. A start with 16 KB writes files, the
                                              next one on the same disk has 4 KB, reads them back and writes more; then the file system is checked.
                                              "virt.sh DIR IDS back" makes the start files of both: the loader has the start line in it, and takes no other.
                                              Works on a copy of the disk with the present start files
  run_internal.py turn WORK                   the picture turned to each side by WindowServer, asked by our program (userspace/rotation), on a copy of
                                              the disk. WORK/turn-*.ppm are the pictures, to be looked at

"Windows" is a small program in the places where Windows has its boot manager. kernel, loader: scripts/release/virt.sh."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import signal
import socket
import struct
import subprocess as sp
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / folder) for folder in ("installer", "kernel", "userspace", "platform/smp", "tests/kernel", "tests/system")]
import disk_layout as layout
import internal_image as image
import last_words

BASE = ROOT / "build/surface-m5/26C60/virt-apfs"
QEMU = ROOT / "build/surface-m2/toolchain/qemu-11.2"
FIRMWARE = QEMU / "qemu/11.2.0/share/qemu"
SECTORS = 1000215216
WINDOWS = image.layout.UUID("EBD0A0A2-B9E5-4433-87C0-68B6B72699C7")
ESP = image.layout.UUID("C12A7328-F81F-11D2-BA4B-00A0C93EC93B")
RESERVED = image.layout.UUID("E3C9E316-0B5C-4DB8-817D-F92DF00215AE")
RECOVERY = image.layout.UUID("DE94BBA4-06D1-4D40-A16A-BFD50179D6AC")
MIB = 2048          # sectors
FOLDER = "Library/SurfaceInstall"
MARK = "Users/Shared/surface-internal"
JOB = "Library/LaunchDaemons/org.droidvm.run.0.plist"
PIECE = 8 << 20
# 27.3-0.8.1: enough for the 12.9 GiB that macOS gets on the Surface. With 16384 the firmware has no such piece, and the loader takes 12.
MEMORY = os.environ.get("SURFACE_MEMORY", "17408")


def fat(disk, first, sectors, label, folders):
    """A FAT32 volume at a place of a disk. FOLDERS: (what, where in it)."""
    with tempfile.TemporaryDirectory(dir=disk.parent) as tmp:
        file = Path(tmp) / "fat"
        image.fat(file, sectors // MIB, label, folders)
        with file.open("rb") as f, disk.open("r+b") as g:
            image.copy(f, g, 0, first * 512, sectors * 512)


def noise(first):
    """What Windows has in a sector."""
    return hashlib.sha512(b"windows %d" % first).digest() * 8


def pieces(file, first, sectors):
    """(place, content) of a part of a disk's file. The holes in it, and what is only zeros, are left out."""
    with open(file, "rb", buffering=0) as f:
        at, end, zero = first * 512, (first + sectors) * 512, bytes(PIECE)
        while at < end:
            try:
                at = max(at, os.lseek(f.fileno(), at, os.SEEK_DATA) // PIECE * PIECE)
            except OSError:
                return
            if at >= end:
                return
            f.seek(at)
            data = f.read(min(PIECE, end - at))
            if data != zero[:len(data)]:
                yield at, data
            at += len(data)


def print_of(file, first, sectors):
    """What is in a part of a disk, and where."""
    digest = hashlib.sha256()
    for at, data in pieces(file, first, sectors):
        digest.update(b"%d %d\n" % (at - first * 512, len(data)))
        digest.update(data)
    return digest.hexdigest()


def line(name, file, first, sectors):
    with open(file, "rb") as f:
        return image.describe(name, f, first * 512, sectors * 512)


@contextlib.contextmanager
def data_volume(disk, *options):
    """The Data volume of the system on a disk that no emulator has."""
    whole = image.attach(disk)
    place = Path(tempfile.mkdtemp())
    try:
        containers = image.containers(whole)
        found = [v["DeviceIdentifier"] for c in containers.values() for v in c["Volumes"] if v["Roles"] == ["Data"]]
        device = image.one(found)
        image.run("diskutil", "mount", *options, "-mountOptions", "noowners", "-mountPoint", str(place), device)
        try:
            yield place
        finally:
            image.run("diskutil", "unmount", device)
    finally:
        sp.run(["hdiutil", "detach", "/dev/" + whole], capture_output=True)
        place.rmdir()


def service(data, script):
    """The service of an earlier test is there and belongs to root; only what is in it changes."""
    job = plistlib.loads((data / JOB).read_bytes())
    job["ProgramArguments"] = ["/bin/sh", "-c", script]
    with (data / JOB).open("r+b") as f:
        f.write(plistlib.dumps(job))
        f.truncate()


def boot_part(disk, first, sectors, files="esp-own"):
    words = disk.parent / last_words.NAME
    words.write_bytes(last_words.content())
    fat(disk, first, sectors, "SURFACEX2", [(words, last_words.NAME), (BASE / files / "EFI", "EFI"), (BASE / files / "License-corecrypto.txt", "License-corecrypto.txt")])


def partition(disk, first, sectors):
    with disk.open("rb") as f:
        f.seek(first * 512)
        return f.read(sectors * 512)


def small(work, source):
    """The part with the system, as a file, its container no larger than it has to be: the emulator would copy zeros for an hour."""
    disk = work / "small.img"
    sp.run(["/bin/cp", "-c", source, disk], check=True)
    whole = image.attach(disk)
    try:
        used = image.containers(whole)[3]
        size = (used["CapacityCeiling"] - used["CapacityFree"]) // (1 << 30) + 6
        image.run("diskutil", "apfs", "resizeContainer", whole + "s3", f"{size}g")
        size = image.containers(whole)[3]["CapacityCeiling"]
    finally:
        sp.run(["hdiutil", "detach", "/dev/" + whole], capture_output=True)
    return disk, size


def prepare(work, system, source, installed=False):
    work.mkdir(mode=0o700)
    source, size = small(work, source)
    whole = size
    if not installed:
        size = 3 << 29
    usb, nvme = work / "usb.img", work / "nvme.img"
    # The internal disk as Windows leaves it, with what was there before in our places.
    ours, at = [], 2048
    table = [layout.entry(ESP, 2048, 534527, "EFI system partition"), layout.entry(RESERVED, 534528, 567295, "Microsoft reserved partition"),
             layout.entry(WINDOWS, 567296, 659999743, "Basic data partition")]
    at = 659999744
    for name, kind, mib in layout.OWN:
        table.append(layout.entry(kind, at, at + mib * MIB - 1, "Basic data partition"))
        ours.append((at, mib * MIB))
        at += mib * MIB
    table.append(layout.entry(RECOVERY, 997115904, 1000212479, "Basic data partition"))
    head, tail = layout.tables(table, SECTORS)
    with nvme.open("w+b") as f:
        f.truncate(SECTORS * 512)
        f.write(head)
        f.seek(SECTORS * 512 - len(tail))
        f.write(tail)
        for a in (567296, 659999744 - 4096, *(a for a, _ in ours), *(a + n - 4096 for a, n in ours), at, 997115904, 1000212479 - 4095):
            f.seek(a * 512)
            f.write(b"".join(noise(a + i) for i in range(4096)))
    stub = BASE / "efi/HelloPayload.efi"
    fat(nvme, 2048, 532480, "SYSTEM", [(stub, "EFI/Microsoft/Boot/bootmgfw.efi"), (stub, "EFI/BOOT/BOOTAA64.EFI")])
    shutil.copyfile(FIRMWARE / "edk2-aarch64-vars.fd", work / "vars.fd")
    if installed:
        # Until WindowServer has shown a picture, which takes longest here, and a minute more.
        with data_volume(source) as data:
            service(data, f"""exec >/{MARK}.txt 2>&1
until pgrep -x WindowServer && pgrep -x loginwindow; do sleep 5; done
sleep 60
dd if=/dev/urandom of=/{MARK} bs=1048576 count=64
shasum -a 256 /{MARK}
mount
diskutil list
sync
/sbin/shutdown -h now
""")
        with source.open("rb") as g:
            places = {p[5]: p[3] * 512 for p in layout.read(g)}
        boot_part(nvme, *ours[0])
        for (first, _), name, n in zip(ours[1:], ("isc", "system"), (500 << 20, whole)):
            with nvme.open("r+b") as f:
                f.seek(first * 512)
                f.write(bytes(4096 * 512))          # what was there before is not part of the container
                for place, data in pieces(source, places[layout.payload_name(name)] // 512, n // 512):
                    f.seek(place - places[layout.payload_name(name)] + first * 512)
                    f.write(data)
        rest = [print_of(nvme, 0, 659999744), print_of(nvme, at, SECTORS - at)]
        source.unlink()
        (work / "facts.json").write_text(json.dumps(dict(ours=ours, rest=rest, end=at, sums=[])))
        return print("PASS one disk, installed", flush=True)
    sp.run(["/bin/cp", "-c", system, usb], check=True)
    with usb.open("rb") as f:
        old = [p for p in layout.read(f) if p[1] != ESP]
    first = max(p[4] for p in old) // MIB * MIB + MIB
    rows = [layout.entry(kind, a, b, name, unique) for _, kind, unique, a, b, name in old]
    rows.append(layout.entry(ESP, first, first + 512 * MIB - 1, "SURFACE-M5"))
    esp, first = first, first + 512 * MIB
    parts = {}
    for name, _, mib in layout.OWN:
        sectors = (size + (1 << 20) - 1 >> 20) * MIB if name == "system" else mib * MIB
        rows.append(layout.entry(layout.PAYLOAD, first, first + sectors - 1, layout.payload_name(name)))
        parts[name] = first, sectors
        first += sectors
    total = first + MIB
    head, tail = layout.tables(rows, total)
    with usb.open("r+b") as f:
        f.truncate(esp * 512)               # what was behind the system is not needed
        f.truncate(total * 512)
        f.write(head)
        f.seek(total * 512 - len(tail))
        f.write(tail)
    with source.open("rb") as g:
        places = {p[5]: p for p in layout.read(g)}

    def carry(name):
        a = places[layout.payload_name(name)][3]
        with usb.open("r+b") as f:
            for at, data in pieces(source, a, parts[name][1]):
                f.seek(at - a * 512 + parts[name][0] * 512)
                f.write(data)

    with ThreadPoolExecutor() as pool:
        jobs = [pool.submit(fat, usb, esp, 512 * MIB, "SURFACEM5", [(BASE / "esp/EFI", "EFI"), (BASE / "esp/License-corecrypto.txt", "License-corecrypto.txt")]),
                pool.submit(boot_part, usb, *parts["boot"]), pool.submit(carry, "isc"), pool.submit(carry, "system")]
        for job in jobs:
            job.result()
        sums = list(pool.map(lambda n: line(n, usb, *parts[n]), parts))
        # What is only zeros is not brought: something else in its place must not matter.
        name, _, _, bits = sums[2].split()
        empty = next(i for i in range(4 * len(bits)) if not int(bits[i // 4], 16) >> (3 - i % 4) & 1)
        with usb.open("r+b") as f:
            f.seek(parts[name][0] * 512 + empty * (4 << 20))
            f.write(noise(1) * 16)
    tool = work / "install"
    sp.run(["xcrun", "clang", "-target", "arm64-apple-macos15", "-std=c17", "-O2", "-Wall", "-Wextra", "-Werror", ROOT / "installer/internal/install.c",
            "-framework", "IOKit", "-framework", "CoreFoundation", "-o", tool], check=True)
    sp.run(["codesign", "-s", "-", "--force", tool], check=True, capture_output=True)
    script = f"""exec >/{FOLDER}/result.txt 2>&1
cd /{FOLDER}
date
./install sums; echo "plan rc=$?"
./install sums --write; echo "write rc=$?"
dd if=/dev/zero of=/dev/rdisk$(diskutil list | sed -n 's,^/dev/disk\\([0-9]*\\) (internal.*,\\1,p' | head -1)s3 bs=4096 count=1; echo "windows rc=$?"
diskutil list
sync
/sbin/shutdown -h now
"""
    with data_volume(usb) as data:
        folder = data / FOLDER
        folder.mkdir()
        shutil.copy(tool, folder / "install")
        (folder / "sums").write_text("".join(sums))
        service(data, script)
    rest = [print_of(nvme, 0, 659999744), print_of(nvme, at, SECTORS - at)]
    source.unlink()
    (work / "facts.json").write_text(json.dumps(dict(ours=ours, rest=rest, end=at, sums=sums)))
    print("PASS two disks", flush=True)


class Machine:
    def __init__(self, work, usb=True, name="run", keyboard=True, more=()):
        self.work, self.log = work, bytearray()
        self.path = work / f"{name}.log"
        self.sock = Path(tempfile.mkdtemp()) / "qmp"
        cmd = [QEMU / "qemu-test", "-M", "virt,gic-version=4,virtualization=on,highmem-ecam=off,highmem-mmio=off", "-cpu", "max,cntfrq=19200000",
               "-smp", "12", "-accel", "tcg", "-m", MEMORY, "-nodefaults", "-no-shutdown", "-display", "none", "-serial", "stdio",
               "-monitor", "none", "-nic", "none", "-device", "ramfb", "-L", FIRMWARE,
               "-drive", f"if=pflash,format=raw,readonly=on,file={FIRMWARE}/edk2-aarch64-code.fd", "-drive", f"if=pflash,format=raw,file={work}/vars.fd",
               "-qmp", f"unix:{self.sock},server=on,wait=off", "-device", "qemu-xhci,id=usb,addr=2",
               "-device", "pcie-root-port,id=rp,bus=pcie.0,addr=1.0,chassis=1", "-drive", f"if=none,id=own,format=raw,discard=unmap,file={work}/nvme.img",
               "-device", "nvme,bus=rp,drive=own,serial=none"]
        cmd += more
        if keyboard:
            cmd += ["-device", "usb-kbd,bus=usb.0", "-device", "usb-mouse,bus=usb.0"]
        if usb:
            cmd += ["-drive", f"if=none,id=data,format=raw,file={work}/usb.img", "-device", "usb-storage,bus=usb.0,drive=data,bootindex=1"]
        self.child = sp.Popen([str(c) for c in cmd], stdin=sp.PIPE, stdout=sp.PIPE, stderr=sp.STDOUT)
        os.set_blocking(self.child.stdout.fileno(), False)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.take()
        self.child.terminate()
        try:
            self.child.wait(5)
        except sp.TimeoutExpired:
            self.child.kill()
            self.child.wait()
        self.path.write_bytes(self.log)

    def take(self):
        with contextlib.suppress(BlockingIOError, TypeError):
            while True:
                data = os.read(self.child.stdout.fileno(), 65536)
                if not data:
                    break
                self.log += data

    def until(self, *words, seconds=90, since=0):
        """The place behind the first of WORDS after SINCE."""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.take()
            places = [(self.log.find(w, since), w) for w in words]
            places = [(i, w) for i, w in places if i >= 0]
            if places:
                i, w = min(places)
                return i + len(w)
            if self.child.poll() is not None:
                break
            time.sleep(0.1)
        raise RuntimeError(f"no {words} within {seconds} s; the end: {bytes(self.log[-1500:])!r}")

    def key(self, text):
        self.child.stdin.write(text)
        self.child.stdin.flush()


def menu(m, since=0):
    """The menu's own words on the serial line: how many entries, and what the loader said about the next start."""
    at = m.until(b"menu: shown ", since=since)
    m.until(b"entries", since=at)
    return at, int(re.match(rb"(\d+)", m.log[at:])[1])


OWN = re.compile(rb"SURFACE-X2 own start Boot([0-9A-F]{4}) kept=(\d): (\w+)")


def plain(m, a=0):
    return re.sub(rb"\033\[[0-9;=?]*[a-zA-Z]", b"", bytes(m.log[a:]))


class Started:
    """The kernel runs: it has set its mark. "before EBS" is the loader's last word, and the firmware can still crash after that."""
    def observe(self, request, monitor, read, log, symbols, deadline, sample):
        while time.monotonic() < deadline:
            if read("_surface_m2_stage") == 3:
                return True
            time.sleep(0.5)
        return False


def started(m, at):
    from collection import DESKTOP_KERNEL, kc
    from k27_full import observe
    m.until(b"SURFACE-M5 APFS before EBS EL2", since=at, seconds=60)
    ok = observe(m.sock, m.log, kc.check_surface_kernel(DESKTOP_KERNEL), time.monotonic() + 30, kc_test=Started())
    m.take()
    assert b"Synchronous Exception" not in m.log, "the firmware has crashed: " + plain(m, m.log.find(b"Synchronous Exception"))[:200].decode("latin1")
    assert ok, "the kernel has not started"


def files(work, usb, own):
    first, sectors = json.loads((work / "facts.json").read_text())["ours"][0]
    with open(work / "usb.img", "rb") as f:
        esp = next(p for p in layout.read(f) if p[1] == ESP)
    for disk, first, sectors, label, folder in ((work / "nvme.img", first, sectors, "SURFACEX2", own), (work / "usb.img", esp[3], esp[4] - esp[3] + 1, "SURFACEM5", usb)):
        fat(disk, first, sectors, label, [(folder / n, n) for n in ("EFI", "License-corecrypto.txt")])
    (work / "entries").write_text(str((own / "EFI/UniXNU/unixnu.toml").read_text().count("[[entry]]")))


def trial(work, source):
    """Exactly the image that goes to the Surface."""
    first, sectors = json.loads((work / "facts.json").read_text())["ours"][0]
    vars_ = work / "vars.fd"
    for damaged in (False, True):
        shutil.copyfile(FIRMWARE / "edk2-aarch64-vars.fd", vars_)
        with source.open("rb") as f, open(work / "nvme.img", "r+b") as g:
            assert os.fstat(f.fileno()).st_size == sectors * 512
            image.copy(f, g, 0, first * 512, sectors * 512)
        if damaged:
            # The second of the two kernels: a file of several (Mach-O, 12), at the beginning of a cluster. The new one was copied last.
            with open(work / "nvme.img", "r+b") as g:
                g.seek(first * 512)
                data = g.read(512 << 20)
                kernels = [m.start() for m in re.finditer(rb"\xcf\xfa\xed\xfe.{8}\x0c\0\0\0", data, re.S) if m.start() % 512 == 0]
                assert len(kernels) == 2, kernels
                g.seek(first * 512 + kernels[1] + (1 << 20))
                g.write(b"damaged")
        # The firmware knows nothing yet, so the first start is by the external disk's menu. The second is without it, as when nobody is there.
        for turn in (1, 2):
            with Machine(work, usb=turn == 1, name=f"trial-{int(damaged)}{turn}") as m:
                if turn == 1:
                    menu(m)
                    m.key(b"2")
                at = m.until(b"trial: ", seconds=120)
                m.until(b"\n", since=at)
                said = plain(m, at).split(b"\r")[0]
                assert said == (b"its turn" if turn == 1 else b"had its turn, the version before starts"), said
                at = m.until(b"menu: timeout, booting default", since=at, seconds=60)
                if turn == 1 and damaged:
                    m.until(b"returned", since=at, seconds=60)
                    # It resets the machine: the menu comes again, now with the version before.
                    at = m.until(b"trial: had its turn", since=at, seconds=120)
                    at = m.until(b"menu: timeout, booting default", since=at, seconds=60)
                started(m, at)
                new = turn == 1 and not damaged
                assert (b"SURFACE-X2 this version is on trial" in plain(m, at)) == new, "the kernel does not know what it is"
        print("PASS " + ("a damaged version on trial restarts, and the one before runs" if damaged else "a version on trial runs once, then the one before"), flush=True)


def menus(work):
    # A third one is the start that registers the cameras (installer/desktop.py --camera-once).
    entries = int((work / "entries").read_text())
    vars_ = work / "vars.fd"
    shutil.copyfile(FIRMWARE / "edk2-aarch64-vars.fd", vars_)
    with Machine(work, name="menus-1") as m:
        at, n = menu(m)
        assert n == 2, f"{n} entries in the external disk's menu"
        assert not OWN.search(plain(m)), "the external disk has asked for the next start"
        m.key(b"2")
        at = m.until(b"boot: starting \\EFI\\BOOT\\BOOTAA64.EFI", since=at)
        first, n = menu(m, at)
        assert n == entries, f"{n} entries in the internal disk's menu"
        said = OWN.search(plain(m))
        assert said, "no word about the next start"
        number, kept, status = said.groups()
        assert (kept, status) == (b"0", b"Success"), said.groups()
        m.key(b"2")
        m.until(b"boot: starting \\EFI\\Microsoft\\Boot\\bootmgfw.efi", since=first)
        m.until(b"Hello from the UniXNU test payload", since=first)
    print("PASS from the external disk to the internal one's menu, and on to Windows", flush=True)
    # The same way to macOS, as in the first start after the installation: the loader and the kernel are the internal disk's. With a
    # firmware that knows nothing yet, or it would go to the internal disk's menu at once.
    shutil.copyfile(FIRMWARE / "edk2-aarch64-vars.fd", vars_)
    with Machine(work, name="menus-1b") as m:
        at, _ = menu(m)
        m.key(b"2")
        at = m.until(b"boot: starting \\EFI\\BOOT\\BOOTAA64.EFI", since=at)
        at, _ = menu(m, at)
        assert OWN.search(plain(m)).groups() == (number, b"0", b"Success")
        m.until(b"menu: timeout, booting default", since=at, seconds=30)
        started(m, at)
        assert b"boot refused" not in m.log
    print("PASS from the external disk to macOS on the internal one", flush=True)
    # Without the external disk, three times: the menu comes by itself, keeps its entry, and macOS after three seconds.
    for i in range(3):
        with Machine(work, usb=False, name=f"menus-{2 + i}") as m:
            at, n = menu(m)
            said = OWN.search(plain(m))
            assert n == entries and said and said.groups() == (number, b"1", b"Success"), (n, said and said.groups())
            if i == 2:
                m.key(b"2")
                m.until(b"boot: starting \\EFI\\Microsoft\\Boot\\bootmgfw.efi", since=at)
            else:
                m.until(b"menu: timeout, booting default", since=at, seconds=30)
                started(m, at)
    print("PASS three starts without the external disk: menu, macOS by itself, Windows by its key", flush=True)
    if entries == 3:
        with Machine(work, usb=False, name="menus-once") as m:
            at, n = menu(m)
            m.key(b"3")
            started(m, at)
            assert b"boot refused" not in m.log and b"menu: timeout" not in m.log[at:]
        print("PASS the start that registers the cameras, by its key alone", flush=True)
    # The start partition is gone: the firmware goes on by itself to what it had before, Windows.
    with emptied(work / "nvme.img", json.loads((work / "facts.json").read_text())["ours"][0][0]), Machine(work, usb=False, name="menus-5") as m:
        m.until(b"Hello from the UniXNU test payload", seconds=60)
        assert b"menu: shown" not in m.log
    print("PASS without our partition the machine starts Windows", flush=True)


@contextlib.contextmanager
def emptied(disk, first):
    """A partition whose first MiB is gone for a while, so that no firmware finds a volume there."""
    with disk.open("r+b") as f:
        f.seek(first * 512)
        kept = f.read(1 << 20)
        f.seek(first * 512)
        f.write(bytes(1 << 20))
    try:
        yield
    finally:
        with disk.open("r+b") as f:
            f.seek(first * 512)
            f.write(kept)


class Desktop:
    """Until the first picture of WindowServer (tests/system/run_desktop.py), or until the system switches itself off."""
    def __init__(self, work, name, seconds, off=False):
        self.work, self.name, self.seconds, self.off = work, name, seconds, off
        self.text = b""
        self.early = b""                # the kernel keeps only the end of what it has said

    def observe(self, request, monitor, read, log, symbols, deadline, sample):
        from kc_guest import console
        begin, shot, first, end = time.monotonic(), 0, None, deadline
        while time.monotonic() < end:
            status = request("query-status")
            if status["status"] == "shutdown":
                (self.work / f"{self.name}-console.log").write_bytes(self.text)
                return self.off
            panic = read("_debugger_panic_str", 8)
            if panic or not status["running"]:
                request("stop")
                request("screendump", filename=str(self.work / f"{self.name}.ppm"))
                with contextlib.suppress(ValueError, RuntimeError):
                    (self.work / f"{self.name}-console.log").write_bytes(console(read, monitor))
                words = crashed(read, monitor, self.work / f"{self.name}-console.log") if panic else ""
                raise RuntimeError(f"the system has stopped: {status}, panic={bool(panic)} {words[:3000]}")
            if time.monotonic() > shot:
                shot = time.monotonic() + 20
                request("stop")
                try:
                    with contextlib.suppress(ValueError, RuntimeError):
                        self.text = console(read, monitor)
                        if time.monotonic() - begin < 60:
                            self.early = self.text
                            (self.work / f"{self.name}-early.log").write_bytes(self.early)
                    request("screendump", filename=str(self.work / f"{self.name}.ppm"))
                    (self.work / f"{self.name}-console.log").write_bytes(self.text)
                    print(f"  {time.monotonic() - begin:4.0f} s: root stage {read('_surface_m5_apfs_stage')}, volumes {read('_surface_m5_mounts')}, "
                          f"{read('_nprocs')} processes, picture {first is not None}", flush=True)
                finally:
                    request("cont")
                if first is None and b"Surface M5 GOP first BGRA frame" in self.text:
                    first = time.monotonic()
                    print(f"  first picture of WindowServer after {first - begin:.0f} s", flush=True)
                    if not self.off:
                        end = first + self.seconds
            time.sleep(2)
        if self.off:
            raise RuntimeError("the system did not switch itself off")
        assert first, "no picture"
        return read("_surface_m5_apfs_stage") == 2 and read("_surface_m5_mounts") == 3 and not read("_debugger_panic_str", 8)


def crashed(read, monitor, file):
    """What the kernel said when it crashed. It is not in its message buffer, so it is written behind it into FILE."""
    from kc_guest import last_text
    text = b""
    with contextlib.suppress(ValueError, RuntimeError):
        text = last_text(read, monitor)
        text = text[max(text.find(b"panic("), 0):]
        with file.open("ab") as f:
            f.write(b"\n== the screen ==\n" + text)
    return text.replace(b"\0", b"").replace(b"\r", b"").decode("latin1")


def whole_system(work, name, usb, check, seconds, keyboard=True, more=()):
    from collection import DESKTOP_KERNEL, kc
    from k27_full import observe
    symbols = kc.check_surface_kernel(DESKTOP_KERNEL)
    with Machine(work, usb=usb, name=name, keyboard=keyboard, more=more) as m:
        m.until(b"SURFACE-M5 APFS before EBS EL2", seconds=150)
        ok = observe(m.sock, m.log, symbols, time.monotonic() + seconds, kc_test=check)
    assert ok, "the system did not get as far as it should"


def compare(work):
    facts, disk = json.loads((work / "facts.json").read_text()), work / "nvme.img"
    now = [print_of(disk, 0, 659999744), print_of(disk, facts["end"], SECTORS - facts["end"])]
    assert now == facts["rest"], "something of Windows, or the table of partitions, has changed"


def install(work):
    shutil.copyfile(FIRMWARE / "edk2-aarch64-vars.fd", work / "vars.fd")
    whole_system(work, "install", True, Desktop(work, "install", 0, off=True), 5400)
    with data_volume(work / "usb.img", "readOnly") as data:
        said = (data / FOLDER / "result.txt").read_text()
    print(said, flush=True)
    assert "plan rc=0" in said and "write rc=0" in said and "PASS: the system is on the internal disk" in said
    assert "windows rc=0" not in said, "a partition of Windows could be written"
    compare(work)
    print("PASS installed; everything of Windows is as it was, to the byte", flush=True)


def boot(work):
    # The firmware gets to know the menu once, as by the way from the external disk (menus); here because there is nothing else to start.
    with emptied(work / "nvme.img", 2048), Machine(work, usb=False, name="boot-first") as m:
        menu(m)
        assert OWN.search(plain(m)).group(3) == b"Success"
    whole_system(work, "boot", False, Desktop(work, "boot", 0, off=True), 5400)
    compare(work)
    text = (work / "boot-early.log").read_bytes() + (work / "boot-console.log").read_bytes()
    said = re.search(rb"Surface NVMe: why=0 place=11 own=0 parts=3 ms=\d+", text)
    assert said, "the internal disk's driver said something else"
    counts = re.findall(rb"diskio (reads=\d+ .*?errors=0 refused=0 again=0 .*?why=0)", text)
    assert counts, "errors of the disk"
    whole = image.attach(work / "nvme.img")
    try:
        for n in (5, 6):
            image.run("/sbin/fsck_apfs", "-n", f"/dev/r{whole}s{n}")
    finally:
        sp.run(["hdiutil", "detach", "/dev/" + whole], capture_output=True)
    with data_volume(work / "nvme.img", "readOnly") as data:
        digest = hashlib.sha256((data / MARK).read_bytes()).hexdigest()
        assert digest in (data / f"{MARK}.txt").read_text(), "the file that was written there is another one"
    print("PASS the desktop from the internal disk alone, a file written, switched off, and the file system is clean;",
          said[0].decode(), counts[-1].decode(), flush=True)


def poke(monitor, room, at, data):
    """Physical memory, by the emulator's debugger: its monitor only reads."""
    path = room / "gdb"
    monitor(f"gdbserver unix:{path},server=on,wait=off")
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
        s.settimeout(10)
        s.connect(str(path))
        for text in ("Qqemu.PhyMemMode:1", f"M{at:x},{len(data):x}:{data.hex()}", "D"):
            s.sendall(b"$" + text.encode() + b"#%02x" % (sum(text.encode()) & 255))
            answer = b""
            while not re.search(rb"\$([^#]*)#..", answer):
                answer += s.recv(4096)
            s.sendall(b"+")
            said = re.search(rb"\$([^#]*)#..", answer)[1]
            assert said == b"OK", (text, said)
    monitor("gdbserver none")


class Off:
    """Until the machine is off. The loader's record (platform/handoff/PowerOff.h) says how far the kernel has come, also after the end."""
    def __init__(self, how, room, console):
        self.how, self.room, self.console = how, room, console

    def observe(self, request, monitor, read, log, symbols, deadline, sample):
        # From the kernel's own arguments: the loader's console cuts long lines.
        args = int(re.search(rb"DARWINBOOT: ARM64 .*? args=0x([0-9a-f]+)", log, re.I | re.S)[1], 16)
        text = bytes(int(v, 16) for v in re.findall(r"0x([0-9a-f]{2})\b", monitor(f"xp /2048bx {args:#x}")))
        found = re.search(rb" x2-off=0x([0-9a-f]+)", text)
        assert found, "the loader has given no way back"
        at = int(found[1], 16)

        def word(offset, size=4):
            line = monitor(f"xp /1{'w' if size == 4 else 'g'}x {at + offset:#x}")
            return int(line.split(":")[1].strip(), 16)
        assert word(0) == 0x46464F32, "no record of the loader"

        def masters():
            """Whether the internal disk (bus 1) may reach the memory: its driver takes that away when it has shut the disk down."""
            return int(monitor("xp /1wx 0x3f100004").split(":")[1].strip(), 16) >> 2 & 1
        used, look, slept = False, 0, 0
        from kc_guest import console

        def said():
            with contextlib.suppress(ValueError, RuntimeError):
                self.console.write_bytes(console(read, monitor))
        print(f"  the loader's record at {at:#x}: {word(32)} regions, {word(36)} pages", flush=True)
        reset = word(24, 8)
        wrong = self.how in ("fault", "return")
        while time.monotonic() < deadline:
            status = request("query-status")
            if not status["running"]:
                break
            if self.how != "crash" and read("_debugger_panic_str", 8):
                # Its words as they are in the program, and then what it writes itself, which takes a while on this machine.
                va, pa = (int(re.search(rb"DARWINBOOT: ARM64 va=(0x[0-9a-f]+) pa=(0x[0-9a-f]+)", log, re.I)[i], 16) for i in (1, 2))
                at_ = read("_debugger_panic_str", 8) - va + pa
                print("  panic:", bytes(int(v, 16) for v in re.findall(r"0x([0-9a-f]{2})\b", monitor(f"xp /300bx {at_:#x}"))).split(b"\0")[0].decode("latin1"), flush=True)
                time.sleep(25)
                request("stop")
                said()
                raise RuntimeError("a panic: " + crashed(read, monitor, self.console)[:3000])
            used = used or bool(masters())
            if time.monotonic() > look:
                look = time.monotonic() + (2 if self.how == "guard" else 20)
                said()
                if self.how == "guard" and not slept and self.console.exists() and b"[x1e-sleep] suspend 1 enter" in self.console.read_bytes():
                    slept = time.monotonic()
                if self.how in ("memory", "compress"):
                    print("  free {} active {} compressor {} pages, segments {} ({} out), swap files {}".format(*(read(name, 4) for name in (
                        "_vm_page_free_count", "_vm_page_active_count", "_c_segment_pages_compressed", "_c_segment_count", "_c_swappedout_count", "_vm_num_swap_files"))), flush=True)
            if wrong and word(40) == 2:
                # A place that nothing is mapped at, or a function that does nothing: "ret" in the record's own page.
                request("stop")
                if self.how == "return":
                    poke(monitor, self.room, at + 256, struct.pack("<I", 0xD65F03C0))
                poke(monitor, self.room, at + 24, struct.pack("<Q", at + (256 if self.how == "return" else X2_AREA)))
                request("cont")
                wrong = False
                print(f"  the firmware's call now {'returns' if self.how == 'return' else 'crashes'}", flush=True)
            time.sleep(1)
        else:
            raise RuntimeError(f"still running, stage {word(40)}")
        said()
        if self.how != "crash" and read("_debugger_panic_str", 8):
            raise RuntimeError("a panic, and it has ended since: " + crashed(read, monitor, self.console)[:3000])
        assert status["status"] == "shutdown" and not wrong, status
        if self.how == "crash":
            assert read("_debugger_panic_str", 8), "it ended without a crash"
            return True
        if self.how == "guard":
            # A restart that no driver knew of: the disk still works, and the loader's way out was not taken.
            stage, reach, seconds = word(40), masters(), time.monotonic() - slept if slept else None
            print(f"  ended {seconds} s after it fell asleep: stage {stage}, the disk may still reach the memory: {reach}", flush=True)
            # Three seconds until the first processor stands still, fifteen until the guard has had enough. The loader's way out (stage 3) was not taken.
            assert 16 < seconds < 40 and reach and stage < 3, f"the system ended in its own way: {seconds}, {stage}, {reach}"
            return True
        stage, place = word(40), [int(p, 16) for p in re.findall(r"PC=([0-9a-f]+)", monitor("info registers -a"))]
        near = [p for p in place if abs(p - reset) < 1 << 20]
        print(f"  {self.how}: off with stage {stage}, processors {len(near)} in the firmware of {len(place)}", flush=True)
        assert used and not masters(), "the disk was not told of the end"
        # Hooked, called and not back, back.
        assert stage == {"halt": 3, "back": 3, "sleep": 3, "memory": 3, "compress": 3, "pages": 3, "empty": 3, "restart": 2, "fault": 4, "return": 4}[self.how]
        assert (len(near) == 1) == (self.how in ("halt", "back", "empty", "memory", "compress", "pages", "sleep"))
        return True


X2_AREA = 64 * 4096         # behind the record's pages


# 27.3-0.9.37. Asleep and awake again, twice, by the way that a user's wish takes (pmset, powerd, IOPMrootDomain), each time until the time is over. What
# the kernel says of each goes into the file. GUARD: the processor that should look when to wake stands still, and the other one restarts the machine.
SLEEP = f"""sleep 20; cd /; say() {{ echo "== $*" >>/{MARK}.txt; date +%s >>/{MARK}.txt; /usr/sbin/sysctl machdep.x1e_sleep kern.waketime kern.sleeptime >>/{MARK}.txt 2>&1; }}
/usr/sbin/sysctl debug.x1e_sleep_max=12 debug.x1e_sleep_enable=1 >/{MARK}.txt 2>&1
# The system refuses until it has come up, which takes this machine five minutes.
for i in 1 2; do say before $i; for t in `seq 1 90`; do case "`/usr/bin/pmset sleepnow 2>&1`" in *Unable*) sleep 5;; *) echo "asked after $t" >>/{MARK}.txt; break;; esac; done; sleep 60; say after $i; done
/usr/bin/pmset -g log | grep -E "Sleep  |Wake  |DarkWake|Failure" | tail -12 >>/{MARK}.txt
dd if=/dev/urandom of=/{MARK} bs=1048576 count=16; shasum -a 256 /{MARK} >>/{MARK}.txt
sync; /sbin/shutdown -h now"""
GUARD = """sleep 20; /usr/sbin/sysctl debug.x1e_sleep_max=600 debug.x1e_sleep_enable=1 debug.x1e_sleep_stuck=1; sync; while :; do /usr/bin/pmset sleepnow; sleep 5; done"""


LOAD = f"""cd /; for i in 1 2 3 4 5 6; do (dd if=/dev/urandom of=/{MARK}.$i bs=262144 count=48; shasum -a 256 /{MARK}.$i >/{MARK}.$i.txt) & done; wait
sync; /usr/sbin/purge
for i in 1 2 3 4 5 6; do shasum -a 256 -c /{MARK}.$i.txt >/{MARK}.$i.again 2>&1 & done; wait
cat /{MARK}.?.again >/{MARK}.txt
dd if=/dev/urandom of=/{MARK} bs=1048576 count=16; shasum -a 256 /{MARK} >>/{MARK}.txt
/usr/sbin/sysctl debug.surface_end=1 >>/{MARK}.txt 2>&1
while :; do date >>/{MARK}.txt; done
"""


# diagnostics/pages.sh and what it starts: (program, source, for the compiler).
PAGES = (("pages-4k", "pages.c", "-DPAGE=4096"), ("pages-16k", "pages.c", "-DPAGE=16384"), *((name, name + ".c", "-DNDEBUG") for name in ("forget", "sharedfile", "changedpage", "fill", "smallwork")))


def pages(said, size):
    """What diagnostics/pages.sh wrote: pages of the right size, every test came to its end, and none found anything wrong."""
    assert f"hw.pagesize: {size}\n" in said, f"not pages of {size}"
    assert re.search(r"^== [0-9:]+ end$", said, re.M), "it did not come to its end"
    # hw.memsize and hw.memsize_usable. In the first runs with 16 KB the 3 GB beside the window were missing, and nobody noticed.
    whole, usable = map(int, re.search(r"^(\d+)\n(\d+)$", said, re.M).groups())
    assert whole - usable < 128 << 20, f"{whole - usable >> 20} MB are missing: the memory beside the window was not taken"
    wrong = [line for line in said.splitlines() if re.search(r"WRONG|FAIL|built for|not found|^ended [^0]", line)]
    assert not wrong and len(re.findall(r"^PASS", said, re.M)) == 4, wrong or "a test has not said PASS"


def compressed(said, size):
    """What diagnostics/fill.c wrote: all was read back right, and the system had to compress for it, and to restore."""
    assert f"hw.pagesize: {size}\n" in said, f"not pages of {size}"
    assert "ended 0\n" in said and "WRONG" not in said, "the program did not read back what it wrote"
    counts = [tuple(map(int, found)) for found in re.findall(r"^compressed (\d+) restored (\d+) pages", said, re.M)]
    assert len(counts) == 2 and counts[0][0] > 10000 and counts[1][1] > counts[0][1] + 10000, f"the system had no need to compress: {counts}"


def off(work, how, old=False, kind=""):
    """OLD: with memory. KIND: with crash, "driver", "stuck" or "trip"."""
    load, how = how == "load", "empty" if how == "load" else how
    facts, disk = json.loads((work / "facts.json").read_text()), work / f"off-{how}"
    shutil.rmtree(disk, ignore_errors=True)
    disk.mkdir(mode=0o700)
    try:
        sp.run(["/bin/cp", "-c", work / "nvme.img", disk], check=True)
        shutil.copyfile(FIRMWARE / "edk2-aarch64-vars.fd", disk / "vars.fd")
        boot_part(disk / "nvme.img", *facts["ours"][0])
        with data_volume(disk / "nvme.img") as data:
            for name in (MARK, MARK + ".txt"):
                (data / name).unlink(missing_ok=True)
            program = "usr/local/libexec/surface-crash"
            if how == "memory":
                program = "usr/local/libexec/surface-fill"
                (data / program).parent.mkdir(parents=True, exist_ok=True)
                sp.run(["clang", "-arch", "arm64", "-O2", "-Wall", "-Wextra", "-Werror", ROOT / "diagnostics/fill.c", "-o", data / program], check=True)
                place = "sysctl vm.swapfileprefix=/System/Volumes/VM/swapfile; " if old else ""
                # The emulator is slow: swapping begins when a tenth of the memory is compressed, not only with more than a half.
                # The copy of the disk has room for 1.8 GB of swap files; with 10 GB instead of 6 it was full, and the system ended the program.
                # 27.3-1.0.4: macOS has 3 GB more, and with them 6 GB need no swapping any more, while 12 GB and more end the program for want of room to swap.
                # So this only says that what is written is read back; the whole of the memory was filled on the Surface itself.
                service(data, f"""{place}sysctl vm.compressor_majorcompact_threshold_divisor=11 vm.compressor_minorcompact_threshold_divisor=10 vm.compressor_unthrottle_threshold_divisor=20 vm.compressor_catchup_threshold_divisor=30
sysctl vm.swapfileprefix >/{MARK}.txt; /{program} 6 >>/{MARK}.txt 2>&1; echo "ended $?" >>/{MARK}.txt
ls -la /private/var/vm >>/{MARK}.txt; sysctl vm.swapusage >>/{MARK}.txt; sync; /sbin/shutdown -h now""")
            if how == "crash":
                (data / program).parent.mkdir(parents=True, exist_ok=True)
                sp.run(["clang", "-arch", "arm64", "-Wall", "-Wextra", "-Werror", ROOT / "diagnostics/crash.c", "-o", data / program], check=True)
            if how == "compress":
                program = "usr/local/libexec/surface-fill"
                (data / program).parent.mkdir(parents=True, exist_ok=True)
                sp.run(["clang", "-arch", "arm64", "-O2", "-Wall", "-Wextra", "-Werror", ROOT / "diagnostics/fill.c", "-o", data / program], check=True)
                service(data, f"""sysctl hw.pagesize >/{MARK}.txt; /{program} 16 easy >>/{MARK}.txt 2>&1; echo "ended $?" >>/{MARK}.txt
sysctl vm.swapusage >>/{MARK}.txt; sync; /sbin/shutdown -h now""")
            if how == "pages":
                folder = data / "usr/local/libexec/surface-pages"
                folder.mkdir(parents=True, exist_ok=True)
                for name, source, flag in PAGES:
                    sp.run(["clang", "-arch", "arm64", "-O2", "-Wall", "-Wextra", "-Werror", flag, ROOT / "diagnostics" / source, "-o", folder / name], check=True)
                shutil.copyfile(ROOT / "diagnostics/pages.sh", folder / "pages.sh")
                service(data, f"/bin/sh /usr/local/libexec/surface-pages/pages.sh quick 1 >/{MARK}.txt 2>&1; sync; /sbin/shutdown -h now")
            if how not in ("memory", "compress", "pages"):
                service(data, f"sleep 5; sync; sleep 2; /usr/sbin/sysctl {dict(driver='debug.surface_end=2', stuck='debug.surface_end=3', trip='debug.surface_words_trip=1 debug.surface_end=2')[kind]} >/{MARK}.txt 2>&1" if kind else
                        f"sleep 5; /{program} yes >/{MARK}.txt 2>&1; sync; /sbin/shutdown -h now" if how == "crash" else f"""cd /; dd if=/dev/urandom of=/{MARK} bs=1048576 count=16
shasum -a 256 /{MARK} >/{MARK}.txt
/usr/sbin/sysctl debug.surface_end=1 >>/{MARK}.txt 2>&1
while :; do date >>/{MARK}.txt; done
""" if how == "empty" and not load else SLEEP if how == "sleep" else GUARD if how == "guard" else LOAD if load else f"sleep 5; sync; /sbin/shutdown -{'r' if how == 'restart' else 'h'} now")
        room = Path(tempfile.mkdtemp())
        before = partition(disk / "nvme.img", *facts["ours"][0]) if how == "crash" else b""
        with emptied(disk / "nvme.img", 2048):
            try:
                whole_system(disk, "off", False, Off(how, room, work / f"off-{how}-console.log"), 7200 if how in ("memory", "compress", "pages") else 1800, more=("-no-reboot",))
            except BaseException:
                # What the kernel said if it crashed, for the disk goes at the end.
                said, text = last_words.words(io.BytesIO(partition(disk / "nvme.img", *facts["ours"][0])))
                print("  the kernel's last words:", said, text[-6000:], sep="\n", flush=True)
                if how in ("memory", "compress", "pages"):
                    with contextlib.suppress(Exception), data_volume(disk / "nvme.img", "readOnly") as data:
                        print("  and what the program had written:", (data / f"{MARK}.txt").read_text(errors="replace"), sep="\n", flush=True)
                raise
        if how == "crash":
            first, sectors = facts["ours"][0]
            now, was = partition(disk / "nvme.img", first, sectors), before
            at = last_words.find(was)
            size = len(last_words.content())
            assert now[:at] == was[:at] and now[at + size:] == was[at + size:], "it wrote somewhere else, too"
            facts_, text = last_words.words(io.BytesIO(now))
            assert facts_ and facts_["times"] == 1 and ("cannot have null func/param" if kind else "a crash that was asked for") in text, (facts_, text[-2000:])
            assert "Surface trace, panic() is at" in text and ("the last words have crashed themselves" in text) == (kind == "trip"), text[-3000:]
            assert kind == "trip" or "Surface journal:\nSurface M61 a line that waits for the next beat\n" in text, text[-3000:]
            print("  " + str(facts_), *text[max(text.find("panic("), 0):].split("\n")[:12], sep="\n  ", flush=True)
        if how == "sleep":
            with data_volume(disk / "nvme.img", "readOnly") as data:
                said = (data / f"{MARK}.txt").read_text()
            print(said, flush=True)
            assert "count=2 aborts=0 last_reason=timer(5)" in said, "it did not sleep twice, or did not wake by the time"
        if how == "memory":
            with data_volume(disk / "nvme.img", "readOnly") as data:
                said = (data / f"{MARK}.txt").read_text()
            print(said, flush=True)
            assert "ended 0" in said, "the program did not read back what it wrote"
            # What the system has given back was told to the disk (TRIM), and nothing around our partitions is different.
            nvme = disk / "nvme.img"
            assert facts["rest"] == [print_of(nvme, 0, facts["ours"][0][0]), print_of(nvme, facts["end"], SECTORS - facts["end"])], "something outside of our partitions is different"
            told = re.findall(rb"diskio .*? frees=(\d+) freed=(\d+)", (work / f"off-{how}-console.log").read_bytes().replace(b"\0", b""))
            print("  free places told to the disk, and their MiB:", *(told[-1:] or [None]), flush=True)
        if how == "compress":
            with data_volume(disk / "nvme.img", "readOnly") as data:
                said = (data / f"{MARK}.txt").read_text(errors="replace")
            print(said, flush=True)
            compressed(said, 4096 if os.environ.get("SURFACE_PAGES") == "4" else 16384)
        if how == "pages":
            with data_volume(disk / "nvme.img", "readOnly") as data:
                said = (data / f"{MARK}.txt").read_text(errors="replace")
            print(said, flush=True)
            pages(said, 4096 if os.environ.get("SURFACE_PAGES") == "4" else 16384)
        if how == "empty":
            # Nothing was written out by the program itself. Nothing may be lost, and nothing left half done.
            whole = image.attach(disk / "nvme.img")
            try:
                for n in (5, 6):
                    image.run("/sbin/fsck_apfs", "-n", f"/dev/r{whole}s{n}")
            finally:
                sp.run(["hdiutil", "detach", "/dev/" + whole], capture_output=True)
            with data_volume(disk / "nvme.img", "readOnly") as data:
                said = (data / f"{MARK}.txt").read_text()
                assert hashlib.sha256((data / MARK).read_bytes()).hexdigest() in said and "surface_end" in said, "what was written last is not there: " + said[:300]
                if load:
                    assert said.count(": OK") == 6, "read back as something else: " + said[:400]
                    for i in range(1, 7):
                        assert hashlib.sha256((data / f"{MARK}.{i}").read_bytes()).hexdigest() in (data / f"{MARK}.{i}.txt").read_text(), i
                    print("  six files written at once, read back from the disk and compared, there and here", flush=True)
                print(f"  the file is whole, and {len(said.splitlines()) - 2} lines were written until the program was ended", flush=True)
    finally:
        if (disk / "off.log").exists():
            shutil.copyfile(disk / "off.log", work / f"off-{how}.log")
        shutil.rmtree(disk, ignore_errors=True)
    print(f"PASS {'load' if load else how}", flush=True)


# The first start writes, the second looks at it and writes, too.
BACK = f"""cd /; if [ ! -e /{MARK}.first ]; then /usr/sbin/sysctl hw.pagesize >/{MARK}.first
for i in 1 2 3 4 5 6; do (dd if=/dev/urandom of=/{MARK}.$i bs=262144 count=48; shasum -a 256 /{MARK}.$i >/{MARK}.$i.txt) & done; wait
else /usr/sbin/sysctl hw.pagesize >/{MARK}.txt
for i in 1 2 3 4 5 6; do shasum -a 256 -c /{MARK}.$i.txt >>/{MARK}.txt 2>&1; done
dd if=/dev/urandom of=/{MARK} bs=1048576 count=16; shasum -a 256 /{MARK} >>/{MARK}.txt; fi
sync; /sbin/shutdown -h now"""


def back(work):
    starts = ((16, "esp-own", MARK + ".first"), (4, "esp-own-4", MARK + ".txt"))
    for kib, files, _ in starts:
        folder = BASE / files / "EFI/UniXNU"
        words = re.findall(r'^args = "(.*)"$', (folder / "unixnu.toml").read_text(), re.M) if folder.exists() else []
        # The line is in the loader, too, and has to be the same there.
        if len(words) != 1 or ("surface-pages=16" in words[0]) != (kib == 16) or words[0].encode("utf-16-le") + b"\0\0" not in (folder / "DarwinBoot.efi").read_bytes():
            raise SystemExit(f"{files} has no start files for pages of {kib} KB: scripts/release/virt.sh DIR IDS back")
    facts, disk = json.loads((work / "facts.json").read_text()), work / "off-back"
    shutil.rmtree(disk, ignore_errors=True)
    disk.mkdir(mode=0o700)
    try:
        sp.run(["/bin/cp", "-c", work / "nvme.img", disk], check=True)
        nvme = disk / "nvme.img"
        with data_volume(nvme) as data:
            for name in ("", ".txt", ".first"):
                (data / (MARK + name)).unlink(missing_ok=True)
            service(data, BACK)
        for kib, files, file in starts:
            shutil.copyfile(FIRMWARE / "edk2-aarch64-vars.fd", disk / "vars.fd")
            boot_part(nvme, *facts["ours"][0], files)
            with emptied(nvme, 2048):
                whole_system(disk, f"back-{kib}", False, Off("back", Path(tempfile.mkdtemp()), work / f"off-back-{kib}-console.log"), 1800, more=("-no-reboot",))
            with data_volume(nvme, "readOnly") as data:
                said = (data / file).read_text()
            assert f"hw.pagesize: {kib * 1024}\n" in said, f"not pages of {kib} KB: {said[:200]}"
            print(f"  a start with pages of {kib} KB came to its end", flush=True)
        assert said.count(": OK") == 6, "what the start before had written is something else: " + said[:600]
        whole = image.attach(nvme)
        try:
            for n in (5, 6):
                image.run("/sbin/fsck_apfs", "-n", f"/dev/r{whole}s{n}")
        finally:
            sp.run(["hdiutil", "detach", "/dev/" + whole], capture_output=True)
        with data_volume(nvme, "readOnly") as data:
            assert hashlib.sha256((data / MARK).read_bytes()).hexdigest() in said, "what was written last is not there"
            for i in range(1, 7):
                assert hashlib.sha256((data / f"{MARK}.{i}").read_bytes()).hexdigest() in (data / f"{MARK}.{i}.txt").read_text(), i
        assert facts["rest"] == [print_of(nvme, 0, facts["ours"][0][0]), print_of(nvme, facts["end"], SECTORS - facts["end"])], "something outside of our partitions is different"
    finally:
        for log in disk.glob("back-*.log"):
            shutil.copyfile(log, work / f"off-{log.name}")
        shutil.rmtree(disk, ignore_errors=True)
    print("PASS back: a start with pages of 16 KB, then one with 4 KB on the same disk", flush=True)


class Turned(Desktop):
    """Every picture that differs from the one before is kept."""
    def observe(self, request, monitor, read, log, symbols, deadline, sample):
        last, begin, shots = [b""], time.monotonic(), self.work

        def asked(what, **more):
            answer = request(what, **more)
            if what == "screendump":
                now = Path(more["filename"]).read_bytes()
                if now != last[0]:
                    last[0] = now
                    (shots / f"turn-{time.monotonic() - begin:04.0f}.ppm").write_bytes(now)
            return answer
        return super().observe(asked, monitor, read, log, symbols, deadline, sample)


def turn(work):
    facts, disk = json.loads((work / "facts.json").read_text()), work / "turn"
    shutil.rmtree(disk, ignore_errors=True)
    disk.mkdir(mode=0o700)
    program, folder, said = "usr/local/libexec/surface-rotation", "Library/LaunchAgents", "Users/Shared/surface-turned.txt"
    try:
        sp.run([sys.executable, "-B", ROOT / "userspace/rotation/build.py", disk / "built"], check=True)
        sp.run(["/bin/cp", "-c", work / "nvme.img", disk], check=True)
        shutil.copyfile(FIRMWARE / "edk2-aarch64-vars.fd", disk / "vars.fd")
        boot_part(disk / "nvme.img", *facts["ours"][0])
        job = plistlib.loads((disk / "built/org.surfacedarwin.rotation.plist").read_bytes())
        # As the agent is started, but it turns once to each side. The login window comes before the desktop and is quick; a turn of the whole desktop
        # takes minutes here, where the processor draws everything (it was looked at once, on 2026-12-30), and is what happens when the login comes in between.
        job["ProgramArguments"] = ["/bin/sh", "-c", f"""for a in 270 90 180 0; do
until /{program} status | grep "^screen  *$a degrees"; do /{program} turn $a; sleep 2; done; sleep 22; done; echo end"""]
        job["StandardOutPath"] = job["StandardErrorPath"] = f"/{said}"
        job["KeepAlive"] = False
        with data_volume(disk / "nvme.img") as data:
            for name in (program, folder):
                (data / name).parent.mkdir(parents=True, exist_ok=True)
            (data / folder).mkdir(exist_ok=True)
            shutil.copy(disk / "built/surface-rotation", data / program)       # may be run from the beginning
            (data / folder / "org.surfacedarwin.rotation.plist").write_bytes(plistlib.dumps(job))
            # launchd takes only what belongs to root, and nobody but the running system can make it so.
            service(data, f"""touch /{said}; chmod 666 /{said}
chown root:wheel /{program} /{folder} /{folder}/org.surfacedarwin.rotation.plist; chmod 755 /{program}; chmod 644 /{folder}/org.surfacedarwin.rotation.plist
until grep -q "^end" /{said}; do sleep 5; done
sync; /sbin/shutdown -h now""")
        with emptied(disk / "nvme.img", 2048):
            whole_system(disk, "turn", False, Turned(disk, "turn", 0, off=True), 3600)
        with data_volume(disk / "nvme.img", "readOnly") as data:
            text = (data / said).read_text()
        print(text, flush=True)
        for angle, size in ((90, "600 x 800"), (180, "800 x 600"), (270, "600 x 800"), (0, "800 x 600")):
            assert re.search(rf"^screen +{angle} degrees, {size}, can be turned$", text, re.M), f"not turned to {angle}"
    finally:
        for f in (*disk.glob("turn-*.ppm"), *disk.glob("turn*.log")):
            shutil.copyfile(f, work / f.name)
        with contextlib.suppress(Exception), data_volume(disk / "nvme.img", "readOnly") as data:
            print("said:", (data / said).read_text(), flush=True)
        shutil.rmtree(disk, ignore_errors=True)
    print("PASS turned to each side", flush=True)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=("prepare", "installed", "install", "files", "menus", "trial", "boot", "off", "turn"))
    ap.add_argument("work", type=Path)
    ap.add_argument("rest", nargs="*")
    options = ap.parse_args()
    os.umask(0o077)
    # Whoever stops this stops the emulator, too. One of them at a time: twelve processors that have to wait for others look like a kernel
    # that hangs (a timeout of vm_page_locks on 2026-12-30, with three of them on one Mac).
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    if options.what in ("prepare", "installed"):
        prepare(options.work, *map(Path, options.rest), installed=options.what == "installed")
    elif options.what == "off":
        back(options.work) if options.rest[0] == "back" else off(options.work, options.rest[0], options.rest[1:] == ["old"], options.rest[1] if options.rest[0] == "crash" and options.rest[1:] else "")
    elif options.what == "files":
        files(options.work, *map(Path, options.rest))
    elif options.what == "trial":
        trial(options.work, *map(Path, options.rest))
    else:
        {"install": install, "menus": menus, "boot": boot, "turn": turn}[options.what](options.work)
