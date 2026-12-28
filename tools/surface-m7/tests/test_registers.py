# SPDX-License-Identifier: MIT
"""No display driver may touch an address where X2 Elite has no register."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
TOOLS = HERE.parents[1]
M6 = TOOLS / "surface-m6"
KERNEL = r"""
#pragma once
#include <cstdint>
#include <cstddef>
void *deviceMemory(uint64_t address, unsigned size);
using IOOptionBits = unsigned; using task_t = int; static task_t kernel_task;
enum { kIODirectionIn = 1, kIODirectionInOut = 3, kIOMapAnywhere = 1, kIOMapInhibitCache = 2, kIOMapReadOnly = 4 };
struct IOMemoryMap { void *p; uint64_t n; uint64_t getLength() { return n; }
    uint64_t getVirtualAddress() { return reinterpret_cast<uint64_t>(p); } void release() {} };
struct IOMemoryDescriptor { uint64_t at; unsigned n;
    static IOMemoryDescriptor *withPhysicalAddress(uint64_t a, unsigned n, unsigned) { return new IOMemoryDescriptor{a, n}; }
    IOMemoryMap *createMappingInTask(task_t, uint64_t, unsigned) { return new IOMemoryMap{deviceMemory(at, n), n}; }
    void release() {} };
struct IOService { static IOService *getResourceService() { return nullptr; }
    void setProperty(const char *, unsigned long long, unsigned) {} };
struct X1EBacklight;
#define OSSafeReleaseNULL(x) do { if (x) (x)->release(); (x) = nullptr; } while (0)
inline void (*whileWaiting)();
inline void IODelay(unsigned) { if (whileWaiting) whileWaiting(); }
"""


def ranges():
    """The table of DisplayMap.h, read as text so that this check stands by itself."""
    text = (M6 / "DisplayMap.h").read_text()
    base = {k: int(v, 16) for k, v in re.findall(r"(\w+) = (0xa[0-9a-f]{6})", text)}
    table = text.split("ranges[] = {", 1)[1].split("};", 1)[0]
    found = [(base[n] + int(o or "0", 16), int(s, 16))
             for n, o, s in re.findall(r"\{(\w+)(?: \+ (0x[0-9a-f]+))?, (0x[0-9a-f]+)\}", table)]
    assert len(found) == table.count("{"), "unread row"
    return base, found


class RegisterTests(unittest.TestCase):
    def test_panel_driver(self):
        # SURFACE_PANEL: another PanelDriver.h, to see that the check would have found it.
        source = Path(os.environ.get("SURFACE_PANEL", M6 / "PanelDriver.h"))
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for folder in ("surface-m6", "stage1-kc/native-display", "IOKit", "kern"):
                (root / folder).mkdir(parents=True)
            shutil.copy(source, root / "surface-m6/PanelDriver.h")
            for name in ("Panel.h", "Window.h", "DisplayMap.h"):
                shutil.copy(M6 / name, root / "surface-m6")
            shutil.copy(TOOLS / "stage1-kc/native-display/X1EEdpAux.h", root / "stage1-kc/native-display")
            (root / "kernel.h").write_text(KERNEL)
            for name in ("surface-m6/TabletAcpi.h", "stage1-kc/native-display/X1EBacklight.h", "IOKit/IODeviceMemory.h", "kern/thread.h"):
                (root / name).write_text("#pragma once\n")
            flags = ["-DWITH_TIMING"] if "void timing(" in source.read_text() else []
            subprocess.run(["clang++", "-std=c++17", "-O1", "-g", *flags, "-I", directory, str(HERE / "registers.cpp"),
                            "-o", str(root / "registers")], check=True)
            subprocess.run([str(root / "registers")], check=True, timeout=30)

    def test_literal_offsets(self):
        base, table = ranges()
        covered = lambda at: at % 4 == 0 and any(a <= at < a + n for a, n in table)
        self.assertTrue(covered(0xAF6C230))
        self.assertFalse(covered(0xAF6C400))
        number = r"(0x[0-9a-fA-F]+|\d+)"
        places = {
            TOOLS / "surface-m7/DisplayBoard.h": [(r"(?<![\w.])(?:get|set)\(" + number, base["dpu"]),
                                                  (r"\bregs\.(?:get|set)\(" + number, base["mdss"]),
                                                  (r"\bcc\.(?:get|set)\(" + number, 0xAF08000)],
            TOOLS / "surface-m7/DisplayEngine.h": [(r"(?<![\w.])(?:get|put)\(" + number, base["dpu"])],
            M6 / "PanelDriver.h": [(r"\bcc\.(?:get|set)\(" + number, 0xAF08000), (r"\baux\.(?:get|set)\(" + number, base["dp3"])],
        }
        seen = 0
        for path, rules in places.items():
            text = path.read_text()
            for pattern, start in rules:
                for literal in re.findall(pattern, text):
                    seen += 1
                    self.assertTrue(covered(start + int(literal, 0)), f"{path.name}: {literal}")
            for address in re.findall(r"\.open\((0x[0-9a-fA-F]+)", text):
                if 0xAE00000 <= int(address, 16) < 0xB000000:
                    seen += 1
                    self.assertTrue(covered(int(address, 16)), f"{path.name}: window {address}")
        self.assertGreater(seen, 20)


if __name__ == "__main__":
    unittest.main()
