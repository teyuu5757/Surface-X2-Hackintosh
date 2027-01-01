# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Stage the optional, manually launched Bluetooth picker on offline Data."""
import hashlib
import os
from pathlib import Path
import stat
import subprocess
import tempfile

NAME = "Surface Bluetooth.app"
FILES = {"Contents/Info.plist": 0o644, "Contents/MacOS/SurfaceBluetooth": 0o755,
         "Contents/_CodeSignature/CodeResources": 0o644}
FOLDERS = ("Contents", "Contents/MacOS", "Contents/_CodeSignature")


def payload(root):
    root = Path(root)
    if root.is_symlink() or not root.is_dir():
        raise ValueError("Unexpected bundle directory")
    expected = set(FILES) | set(FOLDERS)
    paths = {p.relative_to(root).as_posix(): p for p in root.rglob("*")}
    if (set(paths) != expected or any(p.is_symlink() for p in paths.values()) or
            not all(paths[n].is_dir() for n in FOLDERS) or
            not all(paths[n].is_file() and paths[n].stat().st_nlink == 1 for n in FILES)):
        raise ValueError("Unexpected app contents")
    return {n: paths[n].read_bytes() for n in FILES}


def hashes(contents):
    return {k: hashlib.sha256(v).hexdigest() for k, v in contents.items()}


def signed(app):
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", app], check=True)


class AddPicker:
    def __init__(self, data, contents):
        self.data = Path(data).resolve()
        self.apps = self.data / "Applications"
        self.target = self.apps / NAME
        self.contents = contents
        self.installed = False
        if (self.data == Path("/") or (not os.geteuid() and self.data.stat().st_dev in
                {Path("/").stat().st_dev, Path("/Applications").stat().st_dev})):
            raise ValueError("Refusing a live host volume")
        if set(contents) != set(FILES) or not all(contents.values()):
            raise ValueError("Incomplete app")

    def prepare(self):
        s = self.apps.lstat()
        if (not stat.S_ISDIR(s.st_mode) or self.data.stat().st_dev != s.st_dev or
                s.st_uid != os.geteuid() or (s.st_mode & 2) or
                (not os.geteuid() and s.st_gid not in (0, 80))):
            raise ValueError("Unexpected offline Applications directory")
        if self.target.exists() or self.target.is_symlink():
            raise FileExistsError("Refusing to replace an existing application")

    def check(self, app=None):
        app = app or self.target
        if payload(app) != self.contents:
            raise ValueError("Picker contents differ")
        for name, mode in {**dict.fromkeys(("", *FOLDERS), 0o755), **FILES}.items():
            m = (app / name).lstat()
            if (m.st_dev != self.data.stat().st_dev or stat.S_IMODE(m.st_mode) != mode or
                    m.st_uid != os.geteuid() or not os.geteuid() and m.st_gid != 0):
                raise ValueError("Unexpected owner or permissions")
        signed(app)

    def stage(self, app):
        for name in ("", *FOLDERS):
            p = app / name
            p.mkdir()
            if not os.geteuid():
                os.chown(p, 0, 0)
            p.chmod(0o755)
        for name, mode in FILES.items():
            with (app / name).open("xb") as f:
                if not os.geteuid():
                    os.fchown(f.fileno(), 0, 0)
                os.fchmod(f.fileno(), mode)
                if f.write(self.contents[name]) != len(self.contents[name]):
                    raise IOError("Truncated app resource")
                f.flush()
                os.fsync(f.fileno())
        self.check(app)

    def apply(self):
        self.prepare()
        with tempfile.TemporaryDirectory(prefix=".surface-install-", dir=self.apps) as tmp:
            app = Path(tmp) / NAME
            self.stage(app)
            self.prepare()
            app.rename(self.target)
            self.installed = True
            self.check()

    def restore(self):
        if self.installed:
            if payload(self.target) != self.contents:
                raise ValueError("Refusing to remove a changed application")
            for name in FILES:
                (self.target / name).unlink()
            for name in reversed(FOLDERS):
                (self.target / name).rmdir()
            self.target.rmdir()
            self.installed = False
        self.prepare()


# Legacy r6 login item. This byte pattern identifies our old copy during
# migration. New and upgraded installations never register a login item.
LABEL = "org.surfacedarwin.bluetooth.desktop"


def legacy_agent_content():
    import plistlib
    return plistlib.dumps(dict(Label=LABEL, RunAtLoad=True, LimitLoadToSessionType="Aqua",
                               ProgramArguments=["/usr/bin/open", "-W", "/Applications/" + NAME]))


def rename_exclusive(left, right, *, swap=False):
    """Atomic APFS rename. A parked login item must never replace another file."""
    import ctypes
    rename = ctypes.CDLL("/usr/lib/libSystem.B.dylib", use_errno=True).renamex_np
    rename.argtypes = (ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint)
    rename.restype = ctypes.c_int
    if rename(os.fsencode(left), os.fsencode(right), 2 if swap else 4):  # RENAME_SWAP / RENAME_EXCL
        err = ctypes.get_errno()
        raise OSError(err, os.strerror(err))


class UpgradePicker:
    def __init__(self, data, contents, previous):
        self.new = AddPicker(data, contents)
        self.old = AddPicker(data, previous)
        self.data = self.new.data
        self.target = self.new.target
        self.agent = self.data / "Library/LaunchAgents" / (LABEL + ".plist")
        self.parked = self.data / "Library" / ("." + LABEL + ".disabled")
        self.installed = self.moved = False

    def directories(self):
        for folder in (self.new.apps, self.data/"Library", self.agent.parent):
            s = folder.lstat()
            if (not stat.S_ISDIR(s.st_mode) or s.st_dev != self.data.stat().st_dev or
                    s.st_uid != os.geteuid() or s.st_mode & 2 or
                    not os.geteuid() and (s.st_gid not in (0, 80) or
                                         folder != self.new.apps and s.st_mode & 0o020)):
                raise ValueError("Unexpected offline installation directory")

    def legacy(self, path):
        self.directories()
        try:
            s = path.lstat()
        except FileNotFoundError:
            return False
        if (not stat.S_ISREG(s.st_mode) or s.st_nlink != 1 or s.st_dev != self.data.stat().st_dev
                or s.st_uid != os.geteuid() or stat.S_IMODE(s.st_mode) != 0o644
                or (not os.geteuid() and s.st_gid != 0) or s.st_size != len(legacy_agent_content())
                or path.read_bytes() != legacy_agent_content()):
            raise FileExistsError("Refusing to alter an unknown login item")
        return True

    def prepare(self):
        self.directories()
        self.old.check()
        if self.legacy(self.agent) and self.legacy(self.parked):
            raise FileExistsError("Existing login item backup")

    def check(self):
        self.directories()
        self.new.check()
        if self.legacy(self.agent) or (self.moved and not self.legacy(self.parked)):
            raise ValueError("Manual launch check failed")

    def disable_login(self):
        # Move only the validated r6 plist outside LaunchAgents. Preserve its
        # metadata, the signed app and every system and radio daemon.
        self.directories()
        self.new.check()
        if not self.legacy(self.agent):
            return
        rename_exclusive(self.agent, self.parked)
        self.moved = True
        try:
            self.check()
        except BaseException:
            self.restore_login()
            raise

    def restore_login(self):
        if self.moved:
            if not self.legacy(self.parked):
                raise ValueError("Missing login item backup")
            rename_exclusive(self.parked, self.agent)
            self.moved = False
            if not self.legacy(self.agent):
                raise ValueError("Login item restore failed")

    def backup(self, directory):
        import shutil
        self.prepare()
        dest = Path(directory)/NAME
        shutil.copytree(self.target, dest)
        if payload(dest) != self.old.contents:
            raise ValueError("Backup of existing picker differs")
        signed(dest)

    def switch(self, current, replacement):
        self.directories()
        with tempfile.TemporaryDirectory(prefix=".surface-change-", dir=self.new.apps) as tmp:
            staged = Path(tmp)/NAME
            replacement.stage(staged)
            current.check()
            rename_exclusive(staged, self.target, swap=True)
            self.installed = replacement is self.new
            replacement.check()

    def apply(self):
        self.prepare()
        try:
            self.switch(self.old, self.new)
            self.disable_login()
            self.check()
        except BaseException:
            self.restore()
            raise

    def restore(self):
        self.directories()
        self.restore_login()
        if self.installed:
            self.switch(self.new, self.old)
        self.prepare()
