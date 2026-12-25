# SPDX-License-Identifier: MIT
"""Read-only host fixtures and the upstream GPU helpers selected for M7."""
import os
from pathlib import Path
import runpy
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
NATIVE = HERE.parents[1] / "stage1-kc" / "native-gpu"


class AdrenoTests(unittest.TestCase):
    def run_host(self, source, firmware=None):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / source.stem
            subprocess.run(["clang++", "-std=c++17", "-O1", "-g",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            str(source), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)
            if firmware:
                names = runpy.run_path(str(HERE.parent / "firmware.py"))["prepare"](firmware)
                subprocess.run([str(binary), *(str(Path(firmware) / name) for name in names)], check=True)

    def test_trial(self):
        self.run_host(HERE / "trial.cpp", os.getenv("SURFACE_M7_FIRMWARE"))

    def test_surface(self):
        self.run_host(HERE / "adreno.cpp")

    def test_native(self):
        for test in ("adreno_abi", "gpu_pt_2m", "gpu_pt_recycle", "gpu_ring_deps",
                     "gpu_route2", "gpu_slumber", "scanout_fences"):
            with self.subTest(test=test):
                self.run_host(NATIVE / f"test_{test}.cpp")

    def test_arm64(self):
        source = """
        #include "AdrenoProbe.h"
        unsigned streams(const unsigned char *p, unsigned n) { return M7GpuStreams(p, n); }
        int resources(const unsigned char *p, unsigned n, M7GpuResources *out) {
            return M7GpuDsdt(p, n, out);
        }
        unsigned geometry(unsigned id, unsigned mask, unsigned *bytes) {
            return M7GpuGeometry(id, mask, bytes);
        }
        """
        with tempfile.TemporaryDirectory() as directory:
            subprocess.run(["clang", "--target=aarch64-none-elf", "-std=c11", "-ffreestanding",
                            "-Wall", "-Wextra", "-Wno-unused-function", "-Werror", "-I", str(HERE.parent),
                            "-x", "c", "-c", "-", "-o", str(Path(directory) / "probe.o")],
                           input=source, text=True, check=True)
