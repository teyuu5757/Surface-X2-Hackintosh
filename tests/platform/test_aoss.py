# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
MEMORY = """#pragma once
#include <stdint.h>
uint8_t *stubMemory(uint64_t, unsigned, bool);
enum { kIODirectionIn = 1, kIODirectionInOut = 3, kIOMapAnywhere = 1, kIOMapInhibitCache = 2, kIOMapReadOnly = 4 };
typedef int task_t;
static const task_t kernel_task = 0;
struct IOMemoryMap {
    uint8_t *at; unsigned size;
    unsigned getLength() const { return size; }
    uintptr_t getVirtualAddress() const { return uintptr_t(at); }
    void release() { delete this; }
};
struct IOMemoryDescriptor {
    uint8_t *at; unsigned size;
    static IOMemoryDescriptor *withPhysicalAddress(uint64_t a, unsigned n, int way) { return new IOMemoryDescriptor{stubMemory(a, n, way == kIODirectionInOut), n}; }
    IOMemoryMap *createMappingInTask(task_t, int, int) { return new IOMemoryMap{at, size}; }
    void release() { delete this; }
};
#define OSSafeReleaseNULL(x) do { if (x) (x)->release(); (x) = nullptr; } while (0)
"""


class AossTests(unittest.TestCase):
    def test_message(self):
        with tempfile.TemporaryDirectory() as directory:
            kit = Path(directory) / "IOKit"
            kit.mkdir()
            (kit / "IODeviceMemory.h").write_text(MEMORY)
            (kit / "IOLib.h").write_text("#pragma once\nvoid stubSleep(unsigned);\n#define IOSleep stubSleep\n")
            binary = Path(directory) / "aoss"
            subprocess.run(["clang++", "-std=c++17", "-I", directory, "-Wall", "-Wno-deprecated-volatile", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", str(HERE / "aoss.cpp"), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
