#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Offline 26C60 radio payload. The disk installer owns disk identity, mount and GPT/ESP checks."""
import hashlib
import json
import os
from pathlib import Path
import plistlib
import stat
import tempfile

OVERRIDES = "private/var/db/com.apple.xpc.launchd/disabled.plist"
CHANGES = {"com.apple.bluetoothd": False, "com.apple.BlueTool": True,
           "org.x1e.bluetool": False, "org.x1e.wifi.supplicant": False}
FIRMWARE = {
    "amss.bin": "43aadfd3df887f27de74020273aee484bac6a31dd53068f91baf2a9b094d6a68",
    "board-2.bin": "1480382c72a15c07bfd49881e50260150418f40459955662921e42198ec0d3ee",
    "m3.bin": "0e72f44df7defc269fe92dcea25d4d409046c04b77d41c510c52879b3dfc1055",
}
BINS = ("x1e-bluetool", "surface-wifi", "x1e-wpa_supplicant")
FILES = {
    **{"usr/local/libexec/" + binary: 0o755 for binary in BINS},
    "Library/LaunchDaemons/org.x1e.bluetool.plist": 0o644,
    "Library/LaunchDaemons/org.x1e.wifi.supplicant.plist": 0o644,
    "usr/local/etc/x1e-wifi/wpa_supplicant.conf": 0o600,
    **{"usr/local/share/surface-wifi/" + name: 0o644 for name in (*FIRMWARE, "Notice.txt")},
}


def sha(data):
    return hashlib.sha256(data).hexdigest()


def payload(bundle, firmware, blue_plist):
    """Package only known files. Do not import a network, a key or a join profile."""
    bt = plistlib.loads(blue_plist.read_bytes())
    if (bt.get("Label") != "org.x1e.bluetool" or bt.get("MachServices") != {"com.apple.BlueTool": True}
            or bt.get("ProgramArguments") != ["/usr/local/libexec/x1e-bluetool"]):
        raise ValueError("BlueTool service mismatch")
    bt["ThrottleInterval"] = 15
    wifi = dict(Label="org.x1e.wifi.supplicant", ProgramArguments=["/usr/local/libexec/surface-wifi"],
                UserName="root", Umask=63, RunAtLoad=True, KeepAlive={"SuccessfulExit": False},
                ProcessType="Interactive", ThrottleInterval=15)
    data = {"org.x1e.bluetool.plist": plistlib.dumps(bt),
            "org.x1e.wifi.supplicant.plist": plistlib.dumps(wifi),
            "wpa_supplicant.conf": b"ap_scan=1\n"}
    for name in BINS:
        data[name] = (bundle/name).read_bytes()
    for name in (*FIRMWARE, "Notice.txt"):
        data[name] = (firmware/name).read_bytes()
        if name in FIRMWARE and sha(data[name]) != FIRMWARE[name]:
            raise ValueError("Unverified WCN7850 input")
    return {name: data[Path(name).name] for name in FILES}


def overrides(original):
    d = plistlib.loads(original)
    if not isinstance(d, dict) or d.get("com.apple.bluetoothd") is not True:
        raise ValueError("Expected the r3 bluetoothd override")
    return plistlib.dumps({**d, **CHANGES}, fmt=plistlib.FMT_BINARY if original.startswith(b"bplist")
                          else plistlib.FMT_XML, sort_keys=False)


class Update:
    """Single transition from the pinned r3 Data volume. No writes to live macOS."""
    def __init__(self, root, payload, pin, backup):
        self.root = Path(root).resolve()
        if self.root == Path("/") or self.root.stat().st_dev == Path("/").stat().st_dev and os.geteuid() == 0:
            raise ValueError("Refusing live host volume")
        if set(payload) != set(FILES) or not all(payload.values()):
            raise ValueError("Incomplete radio package")
        self.pin, self.backup, self.data = pin, Path(backup), payload
        self.created, self.dirs = [], []
        self.changed = False

    def locate(self, name, make=False):
        p = self.root
        for component in Path(name).parts[:-1]:
            p /= component
            if p.is_symlink():
                raise ValueError("Unsafe service parent")
            if make and not p.exists():
                p.mkdir(mode=0o755)
                self.dirs.append(p)
                p.chmod(0o755)
            if p.exists() and (not p.is_dir() or p.stat().st_dev != self.root.stat().st_dev or
                               p.stat().st_uid != os.geteuid() or p.stat().st_mode & 0o022):
                raise ValueError("Unexpected service parent")
        f = self.root/name
        if f.is_symlink() or (f.exists() and (not f.is_file() or f.stat().st_nlink != 1 or
                f.stat().st_dev != self.root.stat().st_dev or f.stat().st_uid != os.geteuid())):
            raise ValueError("Unexpected service file")
        return f

    @staticmethod
    def put(dst, data, mode, replace=False):
        fd, tmp = tempfile.mkstemp(dir=dst.parent, prefix=".surface-")
        try:
            with os.fdopen(fd, "wb") as out:
                if os.geteuid() == 0:
                    os.fchown(out.fileno(), 0, 0)
                os.fchmod(out.fileno(), mode)
                if out.write(data) != len(data):
                    raise IOError("Short write")
                out.flush()
                os.fsync(out.fileno())
            if replace:
                os.replace(tmp, dst)
            else:
                os.link(tmp, dst)
        finally:
            Path(tmp).unlink(missing_ok=True)

    def save(self):
        old = self.locate(OVERRIDES)
        if stat.S_IMODE(old.stat().st_mode) != 0o644 or sha(old.read_bytes()) != self.pin:
            raise ValueError("Unexpected service configuration")
        overrides(old.read_bytes())
        for name in FILES:
            if self.locate(name).exists():
                raise FileExistsError("Refusing to replace existing radio payload")
        self.backup.mkdir(mode=0o700)
        self.put(self.backup/"disabled.plist", old.read_bytes(), 0o600)
        self.put(self.backup/"manifest.json", json.dumps(
            {"original": self.pin, "absent": sorted(FILES), "changes": CHANGES},
            sort_keys=True).encode(), 0o600)
        self.original()

    def original(self):
        raw = (self.backup/"disabled.plist").read_bytes()
        if sha(raw) != self.pin:
            raise ValueError("Invalid launchd backup")
        return raw

    def apply(self):
        raw = self.original()
        if self.locate(OVERRIDES).read_bytes() != raw:
            raise ValueError("Configuration changed")
        try:
            for name, mode in FILES.items():
                dst = self.locate(name, True)
                self.put(dst, self.data[name], mode)
                self.created.append(name)
            if self.locate(OVERRIDES).read_bytes() != raw:
                raise ValueError("Unexpected concurrent change")
            self.put(self.locate(OVERRIDES), overrides(raw), 0o644, True)
            self.changed = True
            self.check()
        except BaseException:
            self.restore()
            raise

    def check(self):
        for name, mode in {**FILES, OVERRIDES: 0o644}.items():
            target = self.locate(name)
            expected = overrides(self.original()) if name == OVERRIDES else self.data[name]
            if (target.read_bytes() != expected or stat.S_IMODE(target.stat().st_mode) != mode or
                    os.geteuid() == 0 and target.stat().st_gid != 0):
                raise IOError("Radio file mismatch: " + name)

    def restore(self):
        if self.changed:
            cfg = self.locate(OVERRIDES)
            if cfg.read_bytes() != overrides(self.original()):
                raise ValueError("Refusing to overwrite an unexpected configuration")
            self.put(cfg, self.original(), 0o644, True)
            self.changed = False
        for name in reversed(self.created):
            f = self.locate(name)
            if f.read_bytes() != self.data[name]:
                raise IOError("Radio rollback found an unrelated change")
            f.unlink()
        for directory in reversed(self.dirs):
            directory.rmdir()
        self.created.clear()
        self.dirs.clear()
        if self.locate(OVERRIDES).read_bytes() != self.original():
            raise IOError("Radio rollback failed")
