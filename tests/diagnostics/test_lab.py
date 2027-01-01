# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.9. The development driver SurfaceLab: what it opens to a program, that it goes by nothing else, and that no kernel has it."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
MAP = ROOT / "diagnostics/lab/LabMap.h"

CHECK = r"""
#include "LabMap.h"
#include <initializer_list>
#include <stdio.h>
#include <string.h>
int main()
{
    const uint64_t macos = 0x8c0004000ULL;      // measured: dram-base of the Surface's device tree
    for (unsigned i = 0; i < LabPlaces; ++i) {
        const LabPlace &p = labPlaces[i];
        if (!p.name || p.at % 4096 || p.bytes % 4096 || !p.bytes || p.at + p.bytes > macos) return 1;
        for (unsigned j = 0; j < i; ++j)
            if (!strcmp(p.name, labPlaces[j].name) || (p.at < labPlaces[j].at + labPlaces[j].bytes && labPlaces[j].at < p.at + p.bytes)) return 2;
    }
    // Every call there could be: only those of the audio processor, and the question which calls there are.
    unsigned found = 0;
    for (uint64_t top : {0x42000000ULL, 0xc2000000ULL, 0x02000000ULL, 0x84000000ULL, 0xc4000000ULL, 0x32000000ULL, 0x1c2000000ULL})
        for (uint64_t what = 0; what < 0x10000; ++what)
            for (uint64_t first : {0ULL, 1ULL, 2ULL, 13ULL, 36ULL, 37ULL, 0x100000001ULL})
                found += labAllows(top | what, first);
    printf("%u\n", found);
    return unsigned(LabBuffers) <= unsigned(LabPlaces);
}
"""


class Lab(unittest.TestCase):
    def test_map(self):
        with tempfile.TemporaryDirectory() as tmp:
            source, tool = Path(tmp) / "check.cpp", Path(tmp) / "check"
            source.write_text(CHECK)
            subprocess.run(["clang++", "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-I", MAP.parent, source, "-o", tool], check=True)
            done = subprocess.run([tool], capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stdout)
            # Two kinds of the call; one question for any of the 7 first arguments, six calls for two images.
            self.assertEqual(int(done.stdout), 2 * (7 + 6 * 2))

    def test_driver(self):
        """No address and no call that is not in the list, and nobody but root and the admin group."""
        text = re.sub(r"//.*", "", (ROOT / "diagnostics/SurfaceLab.cpp").read_text())
        self.assertEqual(re.findall(r"withPhysicalAddress\(([^,]+),", text), ["p.at"])
        self.assertEqual(len(re.findall(r"smc #0", text)), 1)
        call = text[text.index("IOReturn SurfaceLab::call"):]
        self.assertLess(call.index("labAllows(in[0], in[2])"), call.index("smc #0"))
        first = text[text.index("bool initWithTask"):text.index("return IOUserClient::initWithTask")]
        self.assertIn("kauth_cred_getuid(who) && (kauth_cred_ismember_gid(who, 80, &member) || !member)", first)
        # One long number, and that is the limit for memory of our own.
        self.assertEqual(re.findall(r"0x[0-9a-f]{7,}", text), ["0xfffffff000"])


    def test_absent(self):
        """It lowers the security of the system that has it: it was only in 27.3-0.1.9, for the development of the drivers that followed."""
        self.assertNotIn("SurfaceLab", (ROOT / "kernel/collection.py").read_text())

    def test_same_places(self):
        """The drivers have the places that they were tried with."""
        def places(path):
            found = re.findall(r"^\s*\{(?:\"\w+\", )?(0x[0-9a-f]+), (0x[0-9a-f]+), \w+\},", path.read_text(), re.M)
            return [(int(at, 16), int(size, 16)) for at, size in found]
        self.assertEqual(len(places(MAP)), 13)
        self.assertEqual(places(MAP), places(ROOT / "platform/HardBoard.h")[:13])

if __name__ == "__main__":
    unittest.main()
