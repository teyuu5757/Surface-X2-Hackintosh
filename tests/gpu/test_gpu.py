# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The GPU's driver and the display's frames on this Mac, on models of the hardware."""
import os
from pathlib import Path
import re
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

    def test_picture_beside_its_place(self):
        self.run_host(ROOT / "tests/display/shift.cpp")

    def test_lower_clock_for_films(self):
        self.run_host(HERE / "ease.cpp")

    def test_picture_of_another_size(self):
        self.run_host(HERE / "place.cpp")

    def test_sizes_are_offered_only_when_asked(self):
        """At the start the system hears that nothing is scaled. Other limits come from one place, behind the switch, and only root writes that."""
        source = (ROOT / "drivers/display/SurfaceDisplay.cpp").read_text()
        self.assertEqual(source.count('"RGBLayer_MinScaleFraction", 1)'), 2)        # the panel's and the external display's
        self.assertEqual(source.count('"RGBLayer_MaxScale", 1)'), 2)
        self.assertEqual(source.count('"RGBLayer_MinScaleFraction"'), 3)
        self.assertEqual(source.count("publishSizes(display, wanted)"), 1)
        self.assertEqual(source.count("publishSizes("), 2)
        self.assertEqual(source.count("static unsigned sizesOn;"), 1)
        self.assertNotIn("ANYBODY", next(line for line in source.splitlines() if line.startswith("SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_sizes")))

    def test_refresh_follows_what_is_shown(self):
        self.run_host(ROOT / "tests/display/follow.cpp")

    def test_refresh_follows_what_is_shown_at_90(self):
        self.run_host(ROOT / "tests/display/follow.cpp", flags=["-DNINETY"])

    def test_pointer_and_frames_keep_pace_at_90(self):
        self.run_host(ROOT / "tests/display/pace.cpp", flags=["-DNINETY"])

    def test_ninety_hertz(self):
        """A word on the disk before the first change, back to the old rate and never again in this start if it is not right, and no limit then."""
        rate = (ROOT / "drivers/display/RateDriver.h").read_text()
        obey = rate[rate.index("    void obey()\n"):]
        self.assertLess(obey.index("!beginNinety() ? unsigned(Why::NoNote) : change(asked, false)"), obey.index("ninetyWhy = why;"))
        self.assertLess(obey.index("ninetyWhy = why;"), obey.index("change(was, true)"))
        self.assertIn("ninety && !ninetyWhy && s && Shared::mode(s) == Shared::Saver ? 90 : 0", obey)
        self.assertEqual(rate.count('DataNote::write(ninetyNote, "trying")'), 1)
        # Nothing makes a refresh longer while the new rate is measured; and a panel that rests is no failure.
        self.assertEqual(obey.count("__atomic_store_n(&holds, 1u"), 1)
        self.assertEqual(obey.count("__atomic_store_n(&holds, 0u"), 2)
        self.assertLess(obey.index("__atomic_store_n(&holds, 1u"), obey.index("change(asked, false)"))
        self.assertLess(obey.index("why == Why::Off || why == Why::Busy"), obey.index("ninetyWhy = why;"))
        display = (ROOT / "drivers/display/SurfaceDisplay.cpp").read_text()
        self.assertEqual(display.count('"SurfaceRateCap"'), 2)          # no limit at the start, and what the rate's thread says
        self.assertIn("timing == kMidTimingID && rate->ninety", display)
        agent = (ROOT / "userspace/rotation/SurfaceRotation.m").read_text()
        self.assertIn("kCGConfigureForAppOnly", agent)                  # over when the program ends, and never the user's choice
        self.assertNotIn("kCGConfigurePermanently", agent)
        self.assertNotIn("kCGConfigureForSession", agent)

    def test_refresh_follows_word(self):
        self.run_host(ROOT / "tests/display/follow_note.cpp")

    def test_refresh_follows_switch(self):
        """On after every start, and only root may change that; each version has proven it once before it is used, as a rule before the desktop (FollowNote.h)."""
        source = (ROOT / "drivers/display/SurfaceDisplay.cpp").read_text()
        self.assertIn("static unsigned followWanted = 1;", source)
        self.assertNotIn("ANYBODY", next(line for line in source.splitlines() if line.startswith("SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_follow")))
        self.assertEqual(source.count("f.begin(pace->clock.period"), 1)
        wanted = source[source.index("    const bool wanted = usable && endTimer"):]
        for word in ("&rate->followReady", "&rate->followMay", "&followWanted"):       # proven, a word on the disk, and the switch
            self.assertIn(word, wanted[:wanted.index("\n")])
        rate = (ROOT / "drivers/display/RateDriver.h").read_text()
        proof = rate[rate.index("    void startFollow()\n"):rate.index("    void tellSystem()\n")]
        for steps in (("rest.ready", "followNote.read()", "== m7::FollowWhy::Off) return proveFollow(400);", "settleFollow(why);"),
                      ("    void proveFollow(", "if (call(false)) continue;", "!followNote.begin()) return", "call(true)", "followNote.end(ask.result);", "settleFollow(ask.result)")):   # a word on the disk first
            at = 0
            for step in steps:
                at = proof.index(step, at) + len(step)
        run = rate[rate.index("    void run()\n"):rate.index("    void obey()\n")]
        self.assertLess(run.index("prove();"), run.index("startFollow();"))
        self.assertLess(run.index("startFollow();"), run.index("obey();"))
        self.assertEqual((rate.count("proveFollow(400);"), rate.count("proveFollow(20);")), (1, 1))
        self.assertEqual(rate.count("followNote.tick("), 1)
        self.assertIn("m7::FollowWhy::Off && __atomic_load_n(host.followWanted, __ATOMIC_ACQUIRE) && host.shown(host.who)) proveFollow(20);", rate)
        self.assertEqual(rate.count("__atomic_store_n(&followReady"), 2)       # by the word or the proof, and when it is refused
        self.assertNotIn("followReady = ", rate.replace("bool followReady = false;", ""))
        self.assertNotIn("followReady =", source)

    def test_rate_change(self):
        self.run_host(ROOT / "tests/display/rate.cpp")

    def test_surface(self):
        self.run_host(HERE / "adreno.cpp")

    def test_cursor_layer(self):
        self.run_host(HERE / "layer.cpp")

    def test_display_registers_stay_mapped(self):
        """27.3-0.9.2: a second look at the display's hardware unmapped its registers under the display's own thread, and the kernel crashed."""
        board = (ROOT / "drivers/display/DisplayBoard.h").read_text()
        setup = board[board.index("    unsigned setup(unsigned session) {"):board.index("    void connect(Broker &b) {")]
        self.assertNotIn(".close()", setup)
        self.assertEqual(setup.count("if (!held("), 3)
        self.assertIn("if (!owner->unused() ||", setup)
        driver = (ROOT / "drivers/gpu/GpuDriver.h").read_text()
        # It stays through a sleep, and ends only when the system goes down (27.3-0.9.40).
        self.assertEqual(driver.count("light.ends("), 1)
        # And however often the display was dark, the fast way comes back.
        self.assertNotIn("relit>=", driver)
        self.assertIn("if (b.dark()) lostInRow=0;\n        if (!attached || lostInRow>=20 ||", driver)
        self.assertIn("Broker::read(broker->suspended) && IOPMRootDomainGetWillShutdown());}", driver)
        self.assertIn("!b.unused()", driver[driver.index("    bool lit(Broker &b) {"):driver.index("    template<class T> void recordShow")])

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

    def test_long_work(self):
        """What the GPU driver tells of in the system's log: LongWork.h as the patch brings it."""
        patch = next((ROOT / "drivers/gpu/turnip/patches").glob("0033-*.patch")).read_text()
        header = patch[patch.index("+++ b/driver/LongWork.h"):].split("\ndiff --git")[0].split("\n")[2:]
        self.assertTrue(all(line[:1] == "+" for line in header if line))
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "LongWork.h").write_text("\n".join(line[1:] for line in header) + "\n")
            subprocess.run(["clang++", "-std=c++17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", folder,
                            ROOT / "tests/gpu/long_work.cpp", "-o", f"{folder}/long"], check=True)
            self.assertIn("PASS", subprocess.run([f"{folder}/long"], check=True, capture_output=True, text=True, timeout=60).stdout)

    def test_frequency(self):
        self.run_host(HERE / "scale.cpp")
        self.run_host(HERE / "ladder.cpp")

    def test_far_memory(self):
        self.run_host(HERE / "far.cpp")

    def test_far_driver(self):
        """The driver's own functions, as they stand in GpuDriver.h, on a board that looks at the journal at every touch."""
        text = (ROOT / "drivers/gpu/GpuDriver.h").read_text()
        begin, end = "    // What is about to be touched, on the disk before it is", "    // The core speaks from any thread"
        self.assertEqual((text.count(begin), text.count(end)), (1, 1))
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "far_driver.cpp"
            source.write_text((HERE / "far_driver.inc").read_text().replace("    // turnipFar", text[text.index(begin):text.index(end)]))
            self.run_host(source, flags=["-I", str(ROOT / "drivers/gpu")])

    def test_switches(self):
        """Each switch of SurfaceGPU.cpp, asked as sysctl(8) asks."""
        text = (ROOT / "drivers/gpu/SurfaceGPU.cpp").read_text()
        begin = text.index("// debug.surface_gpu_interrupt. Reading:")
        middle, other = text.index("SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_far"), text.index("// debug.surface_gpu_most (GpuDriver.h)")
        parts = text[begin:text.index("\n", middle) + 1] + text[other:text.index("bool SurfaceGPU::start(")]
        self.assertEqual(parts.count("SYSCTL_OID_MANUAL("), text.count("SYSCTL_OID_MANUAL("))
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "switches.cpp"
            source.write_text((HERE / "switches.inc").read_text().replace("// switches\n", parts))
            self.run_host(source, flags=["-I", str(ROOT / "drivers/gpu")])

    def test_sysmem_trial(self):
        """Mesa's class as the patch brings it: a patch for Mesa inside one for TurnipMetal."""
        text = next((ROOT / "drivers/gpu/turnip/patches").glob("0024-*.patch")).read_text()
        lines = text[text.index("++++ b/src/freedreno/vulkan/tu_sysmem_trial.h\n"):].split("\n")[2:]
        header = []
        for line in lines:
            if not line.startswith("++"):
                break
            header.append(line[2:])
        with tempfile.TemporaryDirectory() as directory:
            (Path(directory) / "tu_sysmem_trial.h").write_text("\n".join(header) + "\n")
            self.run_host(HERE / "sysmem_trial.cpp", flags=["-I", directory])

    def test_zeroed(self):
        """No constructor runs for the driver's Device: nothing in it may count on one."""
        text = (ROOT / "drivers/gpu/GpuDriver.h").read_text()
        device = text[text.index("\nstruct Device {"):]
        device = device[:device.index("\n};")]
        found = set(re.findall(r"^    (?:\w+::)?([A-Z]\w+)(?:<\w+>)? \w+(?:\[[^\]]*\])?(?:, *\w+)*(?:\{[^;()]*\}|=[^;()]*)?;", device, re.M))
        # Seen by reading, for they need the kernel's own headers: all zero.
        read = {"Window", "Journal", "StackGauge", "PlatformClient"}
        # These do not begin with zeros, and are set as a whole before they are used: by begin(), or at the first call of turnipTune().
        assigned = {"Governor": "if (!tuned) {\n            governor={};", "Ladder": "ladder.begin(", "RingTrial": "rings.begin(", "LineTrial": "line.begin(",
                    "Ease": "governor={};governor.set(mode);ease.clear();"}
        here = {"FarMemory": "FarMemory.h", "FirstLight": "Broker.h", "PowerLimit": "../../platform/Shared.h", "OffGate": "GpuOff.h", "OffWord": "GpuOff.h"}
        self.assertEqual(found, read | set(assigned) | set(here))
        for name, words in assigned.items():
            self.assertIn(words, text, name)
        self.assertNotRegex(device, r"^    [\w:<>]+ &\w+", "a reference as a member")
        self.assertNotIn("{*this}", device)
        names = {name: "m7::FarMemory<AnyDevice>" if name == "FarMemory" else name for name in here}
        types = "".join(f'    good&=zero<{names[name]}>("{name}");\n' for name in sorted(here))
        headers = "".join(f'#include "{file}"\n' for file in sorted(set(here.values()))) + "using namespace m7;\nusing namespace surface6;"
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "zeroed.cpp"
            source.write_text((HERE / "zeroed.inc").read_text().replace("    // types\n", types).replace("// headers", headers))
            self.run_host(source, flags=["-I", str(ROOT / "drivers/gpu")])

    def test_gate(self):
        """A register of the GPU is touched in two functions of GpuDriver.h and nowhere else, and both ask the gate first (GpuOff.h)."""
        text = (ROOT / "drivers/gpu/GpuDriver.h").read_text()
        reads = text[text.index("    unsigned rd(unsigned dw) {"):].split("\n    }\n")[0]
        writes = text[text.index("    void wr(unsigned dw,unsigned v) {"):].split("\n    }\n")[0]
        for body, asks, touch in ((reads, "if (!guard.may(dw,false)) return ~0u;", "regs.get("), (writes, "if (!guard.may(dw,true)) return;", "regs.set(")):
            self.assertLess(body.index(asks), body.index(touch))
        # What else is done with that window: it is declared, opened and closed.
        rest = text.replace(reads, "").replace(writes, "")
        for line in re.findall(r".*\bregs\b.*", rest):
            self.assertRegex(line, r"surface6::Window regs, iommu,|regs\.open\(0x3d00000,0x90000,true\)|regs\.close\(\)|^\s*//", line)
        for path in (ROOT / "drivers").rglob("*"):
            if path.suffix in (".h", ".cpp", ".c") and path.name != "GpuDriver.h" and "turnip/patches" not in str(path):
                self.assertNotRegex(path.read_text(errors="replace"), r"(?i)\bopen\(0x0*3d[0-8][0-9a-f]{4}\b", path)

    def test_clock(self):
        """The driver's own functions, as they stand in GpuDriver.h."""
        text = (ROOT / "drivers/gpu/GpuDriver.h").read_text()

        def part(begin, end):
            self.assertEqual(text.count(begin), 1, begin)
            rest = text[text.index(begin):]
            return rest[:rest.index(end)]
        parts = [part("    static constexpr const char *note=", "    // The GPU runs, and now the display is lit"),
                 part("    unsigned tuned=0,tunedBusy=0,tuneFailed=0;", "    // rc29: the display may start after the GPU.")]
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
        self.assertIn("OSTypeAlloc(SurfaceFrameClient)", factory)
        self.assertIn("c->attach(this)", factory)
        self.assertIn("c->start(this)", factory)
        self.assertNotIn("SurfaceFrameClient", display)
        # rc29: the worker and the broker belong to the GPU's own service, not to the display; 27.3-0.0.16: and the programs'
        # connections, which that service makes or refuses.
        for call in ("SurfaceFrames", "SurfaceTurnipClient"):
            self.assertIn(f'isEqualTo("{call}")', service)
            self.assertEqual(factory.count(f'callPlatformFunction("{call}"'), 1)
        # 27.3-0.0.20: nothing makes a client by the name of its class there, for the class is the core's.
        body = src.split("IOReturn XnuCpuMetalAccelerator::newUserClient(")[1]
        self.assertLess(body.index("if (fSurface) {"), body.index("return IOService::newUserClient("))
        self.assertTrue(factory.rstrip().endswith("return rc;\n    }"))
        self.assertIn("kernel_thread_start(worker", service)
        for word in ("GpuDriver.h", "m7::Device", "kernel_thread_start"):
            self.assertNotIn(word, display)

    def test_display_only_displays(self):
        # rc32: on the thread that shows the frames nothing is printed or looked up for others.
        display = (ROOT / "drivers/display/SurfaceDisplay.cpp").read_text()
        for word in ("getResourceService", "copyProperty", "Backlight", "PanelDriver", "oled", "Journal", "snprintf(key"):
            self.assertNotIn(word, display)
        self.assertEqual(display.count("IOLog("), 8)            # two of them when the external display is registered, once in a start; one when the refresh
                                                                # follows no more, which it then does not do again in this start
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
