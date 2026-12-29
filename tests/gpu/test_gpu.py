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

    def test_other_route(self):
        """The driver's side of the route of drivers/gpu/turnip, on a stand-in for the core."""
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "trial"
            subprocess.run(["clang++", "-DSURFACE_TURNIP=1", "-std=c++17", "-O1", "-g", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", str(HERE / "trial.cpp"), "-o", str(binary)], check=True)
            subprocess.run([str(binary), "other"], check=True)
            # And with that route compiled in, as in the kernel, everything of test_trial: the old route is as it was.
            subprocess.run([str(binary)], check=True)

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

    def test_late_frames(self):
        """What WindowServer was doing when a frame came late."""
        with tempfile.TemporaryDirectory() as directory:
            for arch in ("arm64", "arm64e"):
                binary = Path(directory) / arch
                subprocess.run(["clang++", "-arch", arch, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", str(HERE / "watch.cpp"), "-o", str(binary)], check=True)
                if arch == "arm64":
                    subprocess.run([str(binary)], check=True, cwd=directory)

    def test_page_size_in_a_sandbox(self):
        """27.3-0.0.9: the kernel answers two names, only to be read, whatever a sandbox says. Nothing else passes by its policy."""
        patch = (ROOT / "kernel/patches/surface-desktop/0001-page-size-in-a-sandbox.patch").read_text()
        added = "\n".join(l[1:] for l in patch.splitlines() if l.startswith("+") and not l.startswith("+++"))
        self.assertIn("if (!from_kernel && !surface_page_size_query(namestring, req->newptr)) {", added)
        self.assertEqual([l for l in patch.splitlines() if l.startswith("-") and not l.startswith("---")], ["-\tif (!from_kernel) {"])
        self.assertIn("surface-desktop/0001-page-size-in-a-sandbox.patch", (ROOT / "kernel/prepare-kernel.sh").read_text())
        helper = added[added.index("static bool"):added.index("#endif")]
        with tempfile.TemporaryDirectory() as directory:
            source, binary = Path(directory) / "page.c", Path(directory) / "page"
            source.write_text("#include <assert.h>\n#include <stdbool.h>\n#include <stdint.h>\n#include <string.h>\n#include <sys/types.h>\n" + helper + '''int main(void) {
    assert(surface_page_size_query("hw.pagesize", 0) && surface_page_size_query("hw.pagesize_compat", 0));
    assert(!surface_page_size_query("hw.pagesize", 4096) && !surface_page_size_query("hw.pagesize_compat", 1));
    const char *others[] = {"", "hw", "hw.pagesiz", "hw.pagesize2", "hw.pagesize_compat.x", "hw.machine", "kern.bootargs", "vm.pagesize"};
    for (unsigned i = 0; i < sizeof(others) / sizeof(*others); i++) assert(!surface_page_size_query(others[i], 0));
    return 0;
}''')
            subprocess.run(["clang", "-Wall", "-Wextra", "-Werror", str(source), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_client_calls(self):
        self.run_host(HERE / "client.cpp")

    def test_frequency(self):
        self.run_host(HERE / "scale.cpp")
        self.run_host(HERE / "ladder.cpp")

    def test_clock_of_the_other_route(self):
        """The driver's own functions, as they stand in GpuDriver.h."""
        text = (ROOT / "drivers/gpu/GpuDriver.h").read_text()

        def part(begin, end):
            self.assertEqual(text.count(begin), 1, begin)
            rest = text[text.index(begin):]
            return rest[:rest.index(end)]
        parts = [part("    static constexpr const char *note=", "    void rest(Broker &b) {").rsplit("    // WindowServer has left", 1)[0],
                 part("    unsigned tuned=0,tunedBusy=0,tuneFailed=0;", "    // Off the native route"),
                 part("    // A window of WALL us is over", "    void setLevel("), part("    void voted(", "#ifdef SURFACE_TURNIP"),
                 part("    // 27.3-0.0.22: the same on the other route", "#endif")]
        with tempfile.TemporaryDirectory() as directory:
            (Path(directory) / "driver.inc").write_text("".join(parts))
            binary = Path(directory) / "clock"
            subprocess.run(["clang++", "-std=c++17", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-I", directory, str(HERE / "clock.cpp"), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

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
        # 27.3-0.0.16: and the connection of the other route (drivers/gpu/turnip), which that service makes or refuses.
        self.assertEqual(src.count('callPlatformFunction("SurfaceTurnipClient"'), 1)
        self.assertIn('isEqualTo("SurfaceTurnipClient")', service)
        self.assertEqual(src.count('serviceMatching("SurfaceGPU")'), 3)
        # 27.3-0.0.20: nothing makes a client by the name of its class on that route, for the class is the core's.
        body = src.split("IOReturn XnuCpuMetalAccelerator::newUserClient(")[1]
        self.assertLess(body.index("if (routed) {"), body.index("return IOService::newUserClient("))
        self.assertGreater(body.index("if (routed) {"), body.index("type==0x4147u"))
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
