# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""diagnostics/Journal.h against a volume that is mounted late."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
VNODE = r"""
#pragma once
#include <cerrno>
#include <fcntl.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
inline struct Disk { bool mounted = false, readOnly = false; const char *name = ""; int open = 0;
    std::map<std::string, std::string> files; } disk;
inline int live;
inline bool full;                   // no room for another file
inline void *IOMallocData(size_t n) { ++live; return malloc(n); }
inline void IOFreeData(void *p, size_t) { --live; free(p); }
inline unsigned shown, screen;      // calls and characters that reached the text console
#define IOLog(...) (++shown, screen += unsigned(snprintf(nullptr, 0, __VA_ARGS__)))
struct Node { bool root; std::string path; int flags = 0; };
using vnode_t = Node *; using mount_t = Disk *; using vfs_context_t = int; using u_int64 = uint64_t;
struct Statfs { char f_mntonname[64]; };
struct vnode_attr { uint64_t va_fileid, va_data_size, va_nlink; bool sized; };
#define VATTR_SET(a, f, v) ((a)->f = (v), (a)->sized = true)    // only the size is ever set
#define VATTR_INIT(a) (*(a) = {})
#define VATTR_WANTED(a, f) ((void)0)
#define VATTR_IS_SUPPORTED(a, f) true
enum { VNODE_LOOKUP_NOFOLLOW_ANY = 1, UIO_WRITE = 1, UIO_SYSSPACE = 2, IO_APPEND = 2, IO_SYNC = 4, VOLUME_WAIT = 1 };
#undef MNT_WAIT
#define MNT_WAIT 1
inline vfs_context_t vfs_context_kernel() { return 1; }
inline int vfs_context_ucred(int c) { return c; }
inline int vfs_context_proc(int c) { return c; }
inline int vnode_lookup(const char *path, int, vnode_t *out, int) {
    if (!disk.mounted) return ENOENT;
    ++disk.open; *out = new Node{true, path}; return 0; }
inline void vnode_put(vnode_t v) { --disk.open; delete v; }
inline mount_t vnode_mount(vnode_t) { return &disk; }
inline bool vnode_isvroot(vnode_t v) { return v->root; }
inline bool vnode_isreg(vnode_t v) { return !v->root; }
inline bool vfs_isrdonly(mount_t m) { return m->readOnly; }
inline Statfs *vfs_statfs(mount_t m) { static Statfs s; snprintf(s.f_mntonname, sizeof(s.f_mntonname), "%s", m->name); return &s; }
// As in XNU (vfs_vnops.c, vn_open_auth): O_TRUNC empties nothing here; that is the system call's work, or vnode_setattr()'s.
inline int vnode_open(const char *path, int flags, int, int, vnode_t *out, int) {
    const bool there = disk.files.count(path);
    if ((flags & O_EXCL) && there) return EEXIST;
    if (!(flags & O_CREAT) && !there) return ENOENT;
    if (full && (flags & O_CREAT) && !there) return ENOSPC;
    disk.files[path]; ++disk.open; *out = new Node{false, path, flags & (FREAD | FWRITE)}; return 0; }
// What was opened for writing is closed for writing: the kernel counts the writers of a file.
inline int vnode_close(vnode_t v, int flags, int) { if ((flags & (FREAD | FWRITE)) != v->flags) abort(); vnode_put(v); return 0; }
inline int vnode_getattr(vnode_t v, vnode_attr *a, int) {
    a->va_nlink = 1; a->va_fileid = std::hash<std::string>()(v->path) | 1; a->va_data_size = disk.files[v->path].size(); return 0; }
inline int resize, writes;          // what the next calls answer, 0: they do it
inline int vnode_setattr(vnode_t v, vnode_attr *a, int) {
    if (disk.readOnly) return EROFS;
    if (resize) return resize;
    if (v->root || !a->sized) return EINVAL;
    disk.files[v->path].resize(a->va_data_size); return 0; }
inline int vn_rdwr(int, vnode_t v, char *p, int n, uint64_t at, int, int, int, int *left, int) {
    auto &f = disk.files[v->path];
    if (writes) { f.append(p, size_t(n) / 2); return writes; }     // it may have got some way
    if (f.size() != at) return EIO;
    f.append(p, size_t(n)); *left = 0; return 0; }
inline int VNOP_FSYNC(vnode_t, int, int) { return 0; }
inline int pushed, refusal;         // how often the drive was asked to empty its cache, and its answer
inline int VNOP_IOCTL(vnode_t v, unsigned long what, char *, int, int) { pushed += !v->root && what == F_FULLFSYNC; return refusal; }
"""


class JournalTests(unittest.TestCase):
    def test_early_boot(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "sys").mkdir()
            (root / "sys/vnode.h").write_text('} // extern "C"\n#include "mock.h"\nextern "C" {\n')
            (root / "mock.h").write_text(VNODE)
            (root / "sys/mount.h").write_text("#pragma once\n")
            # Without the graphics driver's part, and with it.
            for flags in ([], ["-DSURFACE_M7"]):
                subprocess.run(["clang++", "-std=c++17", "-O1", "-g", "-Wall", "-Wextra", "-fsanitize=address,undefined", *flags,
                                "-fno-sanitize-recover=all", "-include", str(root / "mock.h"), "-I", str(root),
                                str(HERE / "journal.cpp"), "-o", str(root / "journal")], check=True)
                out = subprocess.run([str(root / "journal")], check=True, stdout=subprocess.PIPE, text=True, timeout=60).stdout
                self.assertIn("PASS", out)


class Thin(unittest.TestCase):
    """The fixed lines after the first file (diagnostics/Thin.h)."""
    ROOT = HERE.parents[1]

    def test_rules(self):
        with tempfile.TemporaryDirectory() as directory:
            tool = Path(directory) / "thin"
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-class-memaccess", "-Wno-unknown-warning-option", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            str(HERE / "thin.cpp"), "-o", str(tool)], check=True)
            self.assertIn("PASS", subprocess.run([str(tool)], check=True, stdout=subprocess.PIPE, text=True, timeout=60).stdout)

    def test_beat(self):
        """Figures wait for each other, nothing else waits, and what waits is in the kernel's last words."""
        with tempfile.TemporaryDirectory() as directory:
            tool = Path(directory) / "beat"
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-class-memaccess", "-Wno-unknown-warning-option", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            str(HERE / "beat.cpp"), "-o", str(tool)], check=True)
            print(subprocess.run([str(tool)], check=True, stdout=subprocess.PIPE, text=True, timeout=60).stdout.strip())
        self.assertIn("s->lines + i", (self.ROOT / "drivers/storage/SurfaceNVMe.cpp").read_text())
        self.assertIn("journal.waits = wide && journal.offset && now >= sam::Beat::start;", (self.ROOT / "diagnostics/SurfaceJournal.cpp").read_text())

    def test_every_fixed_line_is_known(self):
        """Who adds a line to one of the reports that come again and again says here that it is one, and a line that counts since the one before it is none of them."""
        fixed = set("".join(re.findall(r'"([^"]*)"', re.search(r"fixed =(.*?);", (self.ROOT / "diagnostics/Thin.h").read_text(), re.S).group(1))).split())
        said = lambda text: set(re.findall(r'Surface M61 (\w+)', text))
        between = lambda name, a, b: (lambda t: t[t.index(a):t.index(b, t.index(a))])((self.ROOT / name).read_text())
        for name, a, b in (("diagnostics/SurfaceJournal.cpp", "void SurfaceJournal::status()", "void SurfaceJournal::resets()"), ("drivers/touch/TouchDriver.h", "void report()", "// What the router made"),
                           ("drivers/bluetooth/BluetoothDriver.h", "void report()", "x1e_bt_tty_get_stats(&tty);"), ("platform/sam/SurfaceSAM.cpp", "void logSerial", "struct PackFacts")):
            words = said(between(name, a, b))
            self.assertTrue(words, name)
            self.assertLessEqual(words, fixed, name)
        self.assertFalse(fixed & {"cputime", "cpumoves", "cpugov", "memclock", "cpumode", "samstate", "cpucachewake", "disklink", "diskrest"})
        cpu = (self.ROOT / "drivers/cpu/SurfaceCPU.cpp").read_text()
        self.assertIn("t = {};", cpu[cpu.index("void SurfaceCPU::record"):cpu.index("void SurfaceCPU::watch")])          # since the last line: so the driver spaces it out
        self.assertIn("seldom() ? 300000u", cpu)


if __name__ == "__main__":
    unittest.main()
