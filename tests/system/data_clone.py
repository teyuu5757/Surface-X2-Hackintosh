# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Keep the APFS write test confined to one disposable regular-file clone."""
import json
import os
from pathlib import Path
import re
import stat
import subprocess as sp
import tempfile

import system_image as system

MARKER = ".surface-m5-clone-check"
GUI_MARKER = "Users/xnu/m5-gui.txt"
GUI_CONTENT = b"surface-m5-desktop\n"


def fingerprint(path):
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode):
        raise ValueError("the system image must be a regular file")
    return info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns


def clone_drive(cmd, src, root):
    disk = root / "disposable.img"
    if "," in str(disk) or os.path.lexists(disk):
        raise ValueError("invalid destination for temporary image")
    before = fingerprint(src)
    original = f"if=none,id=data,format=raw,readonly=on,file={src.resolve()}"
    if cmd.count(original) != 1 or sum(str(a).count(str(src.resolve())) for a in cmd) != 1:
        raise ValueError("expected exactly one read-only source")
    sp.run(["/bin/cp", "-c", src.resolve(), disk], check=True)
    if (disk.samefile(src) or fingerprint(disk)[2] != before[2] or disk.stat().st_nlink != 1 or
            fingerprint(src) != before or system.inspect(disk) != system.inspect(src)):
        raise ValueError("missing or inconsistent temporary image")
    cmd[cmd.index(original)] = f"if=none,id=data,format=raw,file={disk}"
    return disk


def verify_marker(path):
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_size != 4096 or info.st_nlink != 1:
        raise ValueError("unexpected Data marker type, link count or length")
    with os.fdopen(os.open(path, os.O_NOFOLLOW | os.O_RDONLY | os.O_NONBLOCK), "rb") as f:
        if not os.path.samestat(info, os.fstat(f.fileno())):
            raise ValueError("Data marker changed during readback")
        if f.read(4097) != bytes((i * 37 + i // 256 + 11) & 255 for i in range(4096)):
            raise ValueError("Data marker contents do not match")


def check_data(disk, directory, *, written, gui=False):
    # QEMU must be stopped. Only mount the volume whose physical store belongs
    # to this disk image, even when other APFS containers exist on the host.
    report = json.loads((directory / "volumes.json").read_text())
    layout = system.inspect(disk)
    if any(report[k] != v for k, v in layout.items()):
        raise ValueError("unexpected clone layout")
    with system.readonly(disk, layout["sector"]) as whole:
        root, boot, roles = system.attached_group(whole, report)
        if (root, boot) != (report["root"], report["boot"]):
            raise ValueError("clone volume group changed")
        dev = roles["Data"]["DeviceIdentifier"]
        if not re.fullmatch(r"disk[0-9]+s[0-9]+", dev):
            raise ValueError("bad Data identifier")
        # Never descend into a volume for cleanup, even if unmount fails.
        base = Path(tempfile.mkdtemp())
        try:
            sp.run(["diskutil", "mount", "readOnly", "-mountPoint", base, dev],
                   stdout=sp.DEVNULL, check=True)
            try:
                meta = system.plist("diskutil", "info", "-plist", dev)
                if (not os.statvfs(base).f_flag & os.ST_RDONLY or
                        not base.samefile(meta["MountPoint"]) or
                        system.guid(meta["VolumeUUID"]) != system.guid(roles["Data"]["APFSVolumeUUID"])):
                    raise ValueError("wrong Data mount")
                if written:
                    verify_marker(base / MARKER)
                elif os.path.lexists(base / MARKER):
                    raise ValueError("Data marker already exists")
                if gui:
                    path = base / GUI_MARKER
                    if written:
                        if (path.is_symlink() or not path.is_file() or
                                base.resolve() not in path.resolve().parents or
                                path.stat().st_size != len(GUI_CONTENT) or path.read_bytes() != GUI_CONTENT):
                            raise ValueError("GUI-created Data file does not match")
                    elif os.path.lexists(path):
                        raise ValueError("GUI Data test file already exists")
            finally:
                sp.run(["diskutil", "unmount", dev], stdout=sp.DEVNULL, check=True)
        finally:
            base.rmdir()
