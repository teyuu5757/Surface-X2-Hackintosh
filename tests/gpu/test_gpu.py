# SPDX-License-Identifier: MIT
"""Read-only host fixtures and the upstream GPU helpers selected for M7."""
import os
from pathlib import Path
import runpy
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
NATIVE = ROOT / "third_party/snapdragon-hackintosh/stage1-kc/native-gpu"


class AdrenoTests(unittest.TestCase):
    def run_host(self, source, firmware=None, flags=()):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / source.stem
            flags = list(flags)
            if firmware:
                header = Path(directory) / "GpuImages.h"
                mod = runpy.run_path(str(ROOT / "drivers/gpu/firmware.py"))
                names = mod["prepare"](firmware, header)
                names.pop(mod["TRIANGLE"])
                names.pop(mod["WINDOW"])
                names.pop(mod["LAYER"])
                names.pop(mod["PROGRAM"])
                flags += ["-DM7_LOCAL_IMAGES", "-I", directory]
            subprocess.run(["clang++", *flags, "-std=c++17", "-O1", "-g",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            str(source), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)
            if firmware:
                subprocess.run([str(binary), *(str(Path(firmware) / name) for name in names)], check=True)

    def test_trial(self):
        self.run_host(HERE / "trial.cpp", os.getenv("SURFACE_M7_FIRMWARE"))

    def test_display_domain(self):
        self.run_host(ROOT / "tests/display/domain.cpp")

    def test_scanout(self):
        self.run_host(ROOT / "tests/display/display.cpp")

    def test_pointer_and_frames_keep_pace(self):
        self.run_host(ROOT / "tests/display/pace.cpp")

    def test_pointer_and_frames_keep_pace_at_120(self):
        self.run_host(ROOT / "tests/display/pace.cpp", flags=["-DFAST"])

    def test_rate_change(self):
        self.run_host(ROOT / "tests/display/rate.cpp")

    def test_surface(self):
        self.run_host(HERE / "adreno.cpp")

    def test_cursor_layer(self):
        self.run_host(HERE / "layer.cpp")

    def test_client_calls(self):
        self.run_host(HERE / "client.cpp")

    def test_frequency(self):
        self.run_host(HERE / "scale.cpp")
        self.run_host(HERE / "ladder.cpp")

    def test_accelerator_owns_connection(self):
        src = (ROOT / "drivers/gpu/X1ECpuMetal.cpp").read_text()
        display = (ROOT / "drivers/display/SurfaceDisplay.cpp").read_text()
        service = (ROOT / "drivers/gpu/SurfaceGPU.cpp").read_text()
        factory = src.split("IOReturn XnuCpuMetalAccelerator::newUserClient(")[1].split("#endif")[0]
        self.assertIn("OSTypeAlloc(SurfaceMetalClient)", factory)
        self.assertIn("c->attach(this)", factory)
        self.assertIn("c->start(this)", factory)
        self.assertNotIn("OSTypeAlloc(SurfaceMetalClient)", display)
        # rc29: the worker and the broker belong to the GPU's own service, not to the display.
        self.assertIn('isEqualTo("SurfaceMetalBroker")', service)
        self.assertEqual(src.count('callPlatformFunction("SurfaceMetalBroker"'), 2)
        self.assertEqual(src.count('serviceMatching("SurfaceGPU")'), 2)
        self.assertIn("kernel_thread_start(worker", service)
        for word in ("GpuDriver.h", "m7::Device", "kernel_thread_start"):
            self.assertNotIn(word, display)

    def test_display_only_displays(self):
        # rc32: on the thread that shows the frames nothing is printed or looked up for others.
        display = (ROOT / "drivers/display/SurfaceDisplay.cpp").read_text()
        for word in ("getResourceService", "copyProperty", "Backlight", "PanelDriver", "oled", "Journal", "snprintf(key"):
            self.assertNotIn(word, display)
        self.assertEqual(display.count("IOLog("), 5)
        for name in ("refresh(OSObject *owner", "turn(OSObject *owner", "blit(IOMFBSwapIORequest *request)", "swap_begin_gated()"):
            body = display.split("SurfaceDisplay::" + name)[1].split("\n}")[0]
            self.assertLessEqual(body.count("IOLog("), 1 if name.startswith("blit") else 0, name)
            self.assertNotIn("setProperty(", body)
        self.run_host(ROOT / "tests/display/stats.cpp")

    def test_gop_keeps_single_plane(self):
        source = (ROOT / "drivers/display/SurfaceDisplay.cpp").read_text()
        start = source.split("bool SurfaceDisplay::start(IOService *provider)")[1]
        before = start.split("IOMobileFramebufferLegacy::start(provider)")[0]
        guarded = before.split("#ifdef SURFACE_M7")[1].split("#endif")[0]
        self.assertNotIn('setProperty("CursorPlane"', source)
        self.assertNotIn("scan.cursor=", guarded)
        self.assertNotIn("scan.desktop=", guarded)
        self.assertIn("CursorLayer::count(scan.layer->frames)", source)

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
                            "-Wall", "-Wextra", "-Wno-unused-function", "-Werror", "-I", str(ROOT / "platform/acpi"),
                            "-x", "c", "-c", "-", "-o", str(Path(directory) / "probe.o")],
                           input=source, text=True, check=True)
