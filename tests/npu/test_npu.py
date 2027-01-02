# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The NPU: its start, its programs and their calls on a model of the chip, what the driver must keep to, and its installation."""
from pathlib import Path
import json
import lzma
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
UPSTREAM = ROOT / "third_party/snapdragon-hackintosh/stage1-kc"
FIRMWARE = ROOT / "build/surface-m7/npu/firmware"
FLAGS = ["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
sys.path.insert(0, str(ROOT / "installer"))
import ane  # noqa: E402
import npu  # noqa: E402


def code(path):
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", (ROOT / path).read_text(), flags=re.S)


def image(at, room, more=b"", flags=0):
    """An image with one piece, MORE, that takes ROOM bytes from AT on."""
    head = 52 + 32
    return (b"\x7fELF\1\1\1" + bytes(9) + struct.pack("<HHIIIIIHHHHHH", 2, 164, 1, at, 52, 0, flags, 52, 32, 1, 0, 0, 0)
            + struct.pack("<8I", 1, head, at, at, len(more), room, 0x8000005, 4096) + more)


class Model(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        """The three programs with the model, side by side."""
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.work = work = Path(folder.name)
        parts = [UPSTREAM / f"native-display/{n}.c" for n in ("QcomMdt", "QcomRpmh", "QcomSmem", "QcomSmp2p", "QcomGlink")] + [ROOT / "drivers/npu/Wishes.c", UPSTREAM / "native-cdsp/X1ECdspCore.c"]
        # npu-check as it is, but for the names of the functions of the system that user.cpp has in their place.
        names = {"main": "npu_check_main", "IOServiceGetMatchingService": "fake_matching", "IOServiceOpen": "fake_open", "IOServiceClose": "fake_close", "IOObjectRelease": "fake_release",
                 "IOConnectCallStructMethod": "fake_call", "IOConnectSetCFProperties": "fake_properties", "geteuid": "fake_root"}
        jobs = [["clang", "-std=c11", *FLAGS, "-c", str(p), "-o", f"{work}/{p.stem}.o"] for p in parts]
        jobs += [["clang++", "-std=c++17", *FLAGS, *(["-O2"] if t == "user" else []), "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-Wno-missing-field-initializers", "-Wno-unused-variable",
                  "-c", str(ROOT / f"tests/npu/{t}.cpp"), "-o", f"{work}/{t}.o"] for t in ("start", "calls", "user", "engine")]
        jobs += [["clang", "-O2", "-Wall", *(f"-D{a}={b}" for a, b in names.items()), "-c", str(ROOT / "drivers/npu/user/npu-check.c"), "-o", f"{work}/check.o"]]
        running = [subprocess.Popen(j) for j in jobs]
        if [r.wait() for r in running] != [0] * len(running):
            raise RuntimeError("the model does not compile")
        objects = [f"{work}/{p.stem}.o" for p in parts]
        running = [subprocess.Popen(["clang++", *FLAGS, *objects, f"{work}/{t}.o", *more, "-o", f"{work}/{t}"])
                   for t, more in (("start", []), ("calls", []), ("engine", []), ("user", [f"{work}/check.o", "-framework", "CoreFoundation", "-framework", "IOKit"]))]
        if [r.wait() for r in running] != [0] * 4:
            raise RuntimeError("the model does not link")

    def run_model(self, name, *args):
        r = subprocess.run([f"{self.work}/{name}", *args], timeout=60, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout[-2000:] + r.stderr[-2000:])
        self.assertIn("PASS", r.stdout)

    def test_start(self):
        """Votes, secure world, SMMU, shared memory, link and one call, and every step failing; with the owner's firmware too where it is."""
        real = [str(FIRMWARE / n) for n in npu.FILES]
        self.run_model("start", *(real if all(Path(r).is_file() for r in real) else []))

    def test_calls(self):
        """Several programs and threads at once, files, caches, late answers, closing, the end of the NPU, no memory."""
        self.run_model("calls")

    def test_engine(self):
        """The neural engine's requests: to the service and back, pictures and whose they are, services that end, answers that come too late."""
        self.run_model("engine")

    def test_user(self):
        """From npu-check with upstream's library through the driver's door to an NPU that calculates."""
        for name in ("fastrpc_shell_unsigned_3", "libx1e_npu_skel.so"):
            (self.work / name).write_bytes(random.Random(name).randbytes(200001))
        self.run_model("user", str(self.work))


class Npu(unittest.TestCase):
    def test_floats(self):
        """The look at the compiled module (floats.py): what is made and put aside at once, around a loop or behind a jump, is found, and nothing else."""
        sys.path.insert(0, str(ROOT / "drivers/npu/user"))
        import floats

        def places(*lines):
            return [a for _, a, _ in floats.kept(["0 <f>:", *lines])]
        made = " 4: { \tv1.qf32 = vadd(v2.sf,v3.sf) }"
        self.assertEqual(places(made, " 8: { \tvmem(r29+#0x1) = v1 }"), [8])
        self.assertEqual(places(made, " 8: { \tv1.sf = v1.qf32 }", " c: { \tvmem(r29+#0x1) = v1 }"), [])
        self.assertEqual(places(" 4: { \tv1.qf32 = vadd(v2.sf,v3.sf)", " 8:   \tvmem(r0++#0x1) = v1.new }"), [4])
        self.assertEqual(places(made, " 8: { \tv1.cur = vmem(r0+#0x0)", " c:   \tvmem(r1+#0x0) = v1 }"), [])
        self.assertEqual(places(" 4: { \tv3:2.qf32 = vmpy(v0.hf,v1.hf) }", " 8: { \tjump 0x10 <f+0x10> }", " c: { \tv3 = v0 }", " 10: { \tvmemu(r0+#0x0) = v3 }"), [16])
        self.assertEqual(places(" 0: { \tloop0(0x4,#0x4) }", " 4: { \tvmem(r29+#0x1) = v5 }", " 8: { \tv5.qf32 = vadd(v5.qf32,v1.qf32) }  :endloop0"), [4])
        self.assertEqual(places(made, " 8: { \tcall 0x40 <g> }", " c: { \tvmem(r29+#0x1) = v1 }"), [])

    def test_order(self):
        """Not after a start that broke off; and one that ends in good order is none of those."""
        text = code("drivers/npu/SurfaceNpu.cpp")
        begin = text[text.index("int SurfaceNpu::begin()"):text.index("void SurfaceNpu::refused(")]
        order = [begin.index(w) for w in ("b.open(", "Trail::wait()", "image[0].open(", "&closing", ".may()", "&begun, true", "Begin::run(", "p->can.ask(")]
        self.assertEqual(order, sorted(order))
        # Its note goes after a minute, or when the service says that the system ends (while there is a disk), whichever comes first, and does not come back.
        good = text[text.index("void SurfaceNpu::good()"):text.index("void SurfaceNpu::settle()")]
        order = [good.index(w) for w in ("exchange_n(&noted, true", "&begun", "{npuNote}.good()", "&offered", "{aneNote}.good()")]
        self.assertEqual(order, sorted(order))
        self.assertIn("if (!__atomic_load_n(&static_cast<SurfaceNpu *>(self)->noted, __ATOMIC_ACQUIRE)) surface8::Trail{npuNote}.step(what);", text)
        self.assertIn("if (now >= next) {\n            good();", text)
        self.assertIn("uint64_t next = from + proven;", text)
        self.assertIn("d && req->newptr) d->good();", text)
        # One with an open link is never stopped (AdspStart.h).
        run = text[text.index("void SurfaceNpu::run()"):text.index("IOReturn SurfaceNpu::ending(")]
        self.assertEqual(text.count("dsp.stop()"), 1)
        self.assertLess(run.index("!p->dsp.running"), run.index("dsp.stop()"))
        # Programs find the door only when the NPU listens, and only root's get in.
        self.assertEqual(text.count("d->registerService"), 1)
        self.assertIn("l.run(memory.data, memoryAt, open, this)", text)
        door = code("drivers/npu/NpuDoor.h")
        door = door[door.index("IOReturn X1ECdspNpu::newUserClient"):]
        self.assertLess(door.index("clientHasPrivilege(token, kIOClientPrivilegeAdministrator)"), door.index("OSTypeAlloc(X1ECdspUserClient)"))

    def test_shared_rails(self):
        """The rails that the display needs as well never go below what it needs by the NPU, nor by the video unit: everybody's wish goes through one place."""
        text = code("drivers/npu/NpuStart.h")
        self.assertIn("rails = 3, stay = 2", text)
        self.assertIn('i == 0 ? "cx.lvl" : i == 1 ? "mxc.lvl" : "nsp.lvl"', text)
        self.assertIn("if (i < Which::stay) want = b.rails().ask(RailWishes::find(Which::rail(i)), RailWishes::Npu, want);", code("drivers/audio/AdspStart.h"))
        self.assertIn("b.rails().ask(RailWishes::find(names[i]), RailWishes::Video,", code("drivers/video/VideoPower.h"))
        # Nobody else names one of them.
        users = [p for folder in ("drivers", "platform") for p in (ROOT / folder).rglob("*") if p.suffix in (".h", ".cpp") and re.search(r'"(?:cx|mxc|mmcx)\.lvl"', code(p.relative_to(ROOT)))]
        # The GPU's processor has a voice of its own: its driver only tells it the levels.
        self.assertEqual(sorted(p.name for p in users), ["GpuProtocol.h", "NpuStart.h", "RailVotes.h", "SupplyStep.h", "VideoPower.h"])
        self.assertNotIn("powerVote", code("drivers/gpu/GpuProtocol.h"))

    def test_engine_order(self):
        """The neural engine is shown before the NPU starts, only with the owner's sign, after the service's door, and can be hidden."""
        text = code("drivers/npu/SurfaceNpu.cpp")
        begin = text[text.index("int SurfaceNpu::begin()"):text.index("void SurfaceNpu::refused(")]
        self.assertLess(begin.index("Trail::wait()"), begin.index("if (!offer()) hide();"))
        self.assertLess(begin.index("offer()"), begin.index("Begin::run("))
        offer = text[text.index("bool SurfaceNpu::offer()"):text.index("int SurfaceNpu::begin()")]
        order = [offer.index(w) for w in ('"surface-ane"', "there.open(engine)", "show<X1EAneTunnel>", "show<ANEDriver>", "show<H11ANEIn>")]
        self.assertEqual(order, sorted(order))
        self.assertIn('engine = "neural-engine"', text)
        # 27.3-0.5.1: programs look into the device tree. The entry is there from the start and goes where nobody answers.
        self.assertIn('adt_node("ane", [("device_type", cstr("ane"))', (ROOT / "installer/desktop.py").read_text())
        self.assertIn('nameMatching("ane")', text)
        self.assertIn("{ hide(); return false; }", text)
        self.assertIn("SIGN=$DATA/neural-engine", (ROOT / "installer/internal/ane.sh").read_text())
        # Pictures are asked for as the program that names them, never by their place in the system's table.
        self.assertIn("AneSurfaces::of(number, task)", code("drivers/npu/AneDoor.h"))
        self.assertIn("clientHasPrivilege(token, kIOClientPrivilegeAdministrator)", code("drivers/npu/AneDoor.h"))

    def test_engine_installation(self):
        """The script on folders of its own, with a launchctl that only remembers: all or nothing of it, and all of it back."""
        with tempfile.TemporaryDirectory() as work:
            work = Path(work)
            user, system, tools = work / "user", work / "system", work / "tools"
            user.mkdir()
            tools.mkdir()
            for name in ane.TOOLS:
                shutil.copyfile("/usr/bin/true", user / name)
                subprocess.run(["lipo", user / name, "-thin", "arm64e", "-output", user / name], check=True, capture_output=True)
                subprocess.run(["codesign", "-f", "-s", "-", user / name], check=True, capture_output=True)
            self.assertEqual(ane.prepare(work, user), 5)
            folder = work / "ane"
            state = work / "state"
            state.mkdir()
            (tools / "launchctl").write_text(f'''#!/bin/sh
case $1 in
    disable) [ -e {state}/stubborn ] || touch "{state}/${{2#system/}}" ;;
    enable) rm -f "{state}/${{2#system/}}" ;;
    print-disabled) echo "disabled services = {{"; for f in {state}/com.*; do [ -e "$f" ] && echo "        \\"${{f##*/}}\\" => disabled"; done; echo "}}" ;;
    bootout) echo "$2" >> {state}/out; exit 3 ;;
esac
''')
            (tools / "launchctl").chmod(0o755)
            text = (folder / "ane.sh").read_text()
            for a, b in (("DATA=/private/var/db", f"DATA={system}/db"), ("LOCAL=/usr/local", f"LOCAL={system}/local"), ("JOBS=/Library", f"JOBS={system}/Library"), ("chown root:wheel", "true"),
                         ("PATH=/usr/bin", f"PATH={tools}:/usr/bin")):
                self.assertIn(a, text)
                text = text.replace(a, b)
            (folder / "ane.sh").write_text(text.replace('"$(id -u)" = 0', "0 = 0"))

            def run(*args):
                r = subprocess.run(["sh", folder / "ane.sh", *args], capture_output=True, text=True)
                return r.returncode, r.stdout + r.stderr
            self.assertEqual(run()[0], 0)
            self.assertIn("npu.sh comes first", run("--install")[1])
            self.assertFalse(system.exists())
            for name in ("db/surface-2076/x", "local/lib/libcdsprpc.dylib", "local/lib/dsp/libx1e_npu_skel.so"):
                (system / name).parent.mkdir(parents=True, exist_ok=True)
                (system / name).write_bytes(b"x")
            before = sorted(p.relative_to(system) for p in system.rglob("*") if p.is_file())
            # Apple's service that cannot be switched off: no sign, so that the system sees no neural engine.
            (state / "stubborn").touch()
            self.assertIn("could not be switched off", run("--install")[1])
            self.assertFalse((system / "db/surface-2076/neural-engine").exists())
            (state / "stubborn").unlink()
            result, said = run("--install")
            self.assertEqual((result, "PASS" in said, said.count("  off: com.apple")), (0, True, 2), said)
            self.assertTrue((system / "db/surface-2076/neural-engine").is_file())
            self.assertEqual((system / "local/libexec/x1e-aned").stat().st_mode & 0o777, 0o755)
            self.assertEqual(run("--install")[1].count("the same already"), 5)
            result, said = run("--remove")
            self.assertEqual((result, "PASS" in said, said.count("  on: com.apple")), (0, True, 2), said)
            self.assertEqual(sorted(p.relative_to(system) for p in system.rglob("*") if p.is_file()), before)
            (folder / "x1e-aned").write_bytes(b"broken")
            self.assertIn("did not arrive whole", run("--install")[1])

    def test_installation(self):
        """The script on folders of its own instead of the system's: brings the files, notices a broken one, and takes only those away."""
        with tempfile.TemporaryDirectory() as work:
            work = Path(work)
            owner, user, system = work / "owner", work / "user", work / "system"
            owner.mkdir()
            user.mkdir()
            (owner / "cdsp_dtbs.elf").write_bytes(image(0x91900000, 0x1000))
            for name in npu.SHELL:
                (owner / name).write_bytes(image(0, 0x1000, name.encode(), 0x81))
            (user / "libx1e_npu_skel.so").write_bytes(image(0, 0x1000, b"x", 0x73))
            for name in npu.TOOLS:
                shutil.copyfile("/usr/bin/true", user / name)
                subprocess.run(["lipo", user / name, "-thin", "arm64e", "-output", user / name], check=True, capture_output=True)
                subprocess.run(["codesign", "-f", "-s", "-", user / name], check=True, capture_output=True)
            for wrong, says in ((image(0x8b900000, 0x1000, b"GLYMUR"), "not for this machine"), (image(0x8d900000, 0x4001000, b"GLYMUR"), "not for this machine"),
                                (image(0x8d900000, 0x1000, b"HAMOA"), "another chip"), (b"MZ" + bytes(200), "not an image")):
                (owner / "qccdsp8480.mbn").write_bytes(wrong)
                with self.assertRaisesRegex(ValueError, says):
                    npu.prepare(work, owner, user)
            (owner / "qccdsp8480.mbn").write_bytes(image(0x8d900000, 0x4000000, b"GLYMUR"))
            # The audio processor's library of the same name.
            (owner / "libc++.so.1").write_bytes(image(0, 0x1000, b"", 0x79))
            with self.assertRaisesRegex(ValueError, "generation 81"):
                npu.prepare(work, owner, user)
            (owner / "libc++.so.1").write_bytes(image(0, 0x1000, b"", 0x81))
            self.assertEqual(npu.prepare(work, owner, user), 9)
            folder = work / "npu"
            text = (folder / "npu.sh").read_text()
            for a, b in (("/private/var/db", f"{system}/db"), ("LOCAL=/usr/local", f"LOCAL={system}/local"), ('"$(id -u)" = 0', "0 = 0"), ("chown root:wheel", "true")):
                self.assertIn(a, text)
                text = text.replace(a, b)
            (folder / "npu.sh").write_text(text)

            def run(*args):
                r = subprocess.run(["sh", folder / "npu.sh", *args], capture_output=True, text=True)
                return r.returncode, r.stdout + r.stderr
            self.assertEqual(run()[0], 0)
            self.assertFalse(system.exists())
            result, said = run("--install")
            self.assertEqual((result, "PASS" in said), (0, True), said)
            there = system / "db/surface-2076"
            self.assertEqual(sorted(p.name for p in there.iterdir()), sorted(npu.FILES))
            self.assertEqual(sorted(p.name for p in (system / "local/lib/dsp").iterdir()), sorted([*npu.SHELL, *npu.MADE]))
            self.assertEqual(sorted(p.name for p in (system / "local/bin").iterdir()), ["npu-check", "x1e-npu-bench"])
            self.assertEqual((system / "local/bin/npu-check").stat().st_mode & 0o777, 0o755)
            (there / "qcadsp8480.mbn").write_bytes(b"of another driver")
            self.assertEqual(run("--install")[1].count("the same already"), 9)
            (folder / "qccdsp8480.mbn").write_bytes(b"x")
            result, said = run("--install")
            self.assertEqual((result, "did not arrive whole" in said), (1, True))
            self.assertEqual((there / "qccdsp8480.mbn").read_bytes(), (owner / "qccdsp8480.mbn").read_bytes())
            self.assertEqual(run("--remove")[0], 0)
            self.assertEqual([p.name for p in there.iterdir()], ["qcadsp8480.mbn"])
            self.assertEqual([p for p in (system / "local").rglob("*") if p.is_file()], [])


class Answers(unittest.TestCase):
    def test_a_calculation_ends(self):
        """27.3-1.1.2: what the service tells a program is read as Apple's ANEServices reads it, and nothing else in the service answers a calculation."""
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory) / "cdsp-npu"
            shutil.copytree(ROOT / "third_party/snapdragon-hackintosh/cdsp-npu", folder)
            for patch in sorted((ROOT / "drivers/npu/user/patches").glob("*.patch")):
                subprocess.run(["patch", "-s", "-F", "0", "-d", folder, "-p1", "-i", patch], check=True)
            service = (folder / "ane_system/x1e_aned.mm").read_text()
            start = service.index("static void answer_at_once(")
            (Path(directory) / "answers.inc").write_text(service[start:service.index("/* (the answers end) */")])
            subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", directory,
                            ROOT / "tests/npu/answers.cpp", "-o", f"{directory}/answers"], check=True)
            self.assertIn("PASS", subprocess.run([f"{directory}/answers"], check=True, capture_output=True, text=True, timeout=60).stdout)
        self.assertEqual((service.count("answer_at_once(cb, transHandle, progHandle, ok);"), service.count("answer_later(resp.asyncRefs, transHandle, progHandle);"), service.count("asyncRefs[")), (1, 1, 0))


class Weights(unittest.TestCase):
    def test_the_files_own_pages(self):
        """27.3-1.1.3: what the service keeps of a network's weights is the saved file, mapped for reading, and both who save one say so."""
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory) / "cdsp-npu"
            shutil.copytree(ROOT / "third_party/snapdragon-hackintosh/cdsp-npu", folder)
            for patch in sorted((ROOT / "drivers/npu/user/patches").glob("*.patch")):
                subprocess.run(["patch", "-s", "-F", "0", "-d", folder, "-p1", "-i", patch], check=True)
            service = (folder / "ane_system/x1e_aned.mm").read_text()
            subprocess.run(["xcrun", "clang++", "-arch", "arm64", "-mmacosx-version-min=27.0", "-O1", "-w", "-std=c++17", "-DACCELERATE_NEW_LAPACK", "-fobjc-arc", "-I", folder, ROOT / "tests/npu/weights.mm",
                            *(x for f in ("Foundation", "IOSurface", "Accelerate", "IOKit", "CoreFoundation") for x in ("-framework", f)), "-o", f"{directory}/weights"], check=True)
            self.assertIn("PASS", subprocess.run([f"{directory}/weights", directory], check=True, capture_output=True, text=True, timeout=120).stdout)
        self.assertEqual((service.count("save_plan_cache("), service.count("*ent.npu_tmpl, &ent.npu_tmpl->host_wt_init)")), (2, 2))


class Keep(unittest.TestCase):
    def test_few_networks(self):
        """27.3-1.1.3: what the service deletes on the disk, and that it asks only its own list for what is loaded."""
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory) / "cdsp-npu"
            shutil.copytree(ROOT / "third_party/snapdragon-hackintosh/cdsp-npu", folder)
            for patch in sorted((ROOT / "drivers/npu/user/patches").glob("*.patch")):
                subprocess.run(["patch", "-s", "-F", "0", "-d", folder, "-p1", "-i", patch], check=True)
            service = (folder / "ane_system/x1e_aned.mm").read_text()
            subprocess.run(["xcrun", "clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", folder, ROOT / "tests/npu/keep.cpp",
                            "-o", f"{directory}/keep"], check=True)
            Path(directory, "room").mkdir()
            self.assertIn("PASS", subprocess.run([f"{directory}/keep", f"{directory}/room"], check=True, capture_output=True, text=True, timeout=60).stdout)
        self.assertEqual((service.count("keep::once("), service.count("keep_few_networks();"), service.count("keep::used(")), (1, 1, 1))
        self.assertIn("for (const auto &kv : g_cache().byId) if (sanitize_cache_id(kv.first) == name) return true;", service)

    def test_the_copy_of_a_temporary_one(self):
        """112 of 127 folders were empty (27.3-1.1.3): one for every start, of a network that has nothing to copy."""
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory) / "cdsp-npu"
            shutil.copytree(ROOT / "third_party/snapdragon-hackintosh/cdsp-npu", folder)
            for patch in sorted((ROOT / "drivers/npu/user/patches").glob("*.patch")):
                subprocess.run(["patch", "-s", "-F", "0", "-d", folder, "-p1", "-i", patch], check=True)
            service = (folder / "ane_system/x1e_aned.mm").read_text()
            begin = service.index("static std::string persist_tmp_mil_dir(")
            Path(directory, "persist.inc").write_text(service[begin:service.index("\n}\n", begin) + 3])
            subprocess.run(["xcrun", "clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fobjc-arc", "-I", directory, ROOT / "tests/npu/copy.mm", "-framework", "Foundation", "-o", f"{directory}/copy"],
                           check=True)
            Path(directory, "room").mkdir()
            self.assertIn("PASS", subprocess.run([f"{directory}/copy", f"{directory}/room"], check=True, capture_output=True, text=True, timeout=60).stdout)


class Pictures(unittest.TestCase):
    def test_another_programs_picture(self):
        """15,490 errors in the system's log in one start of 27.3-1.1.3: every picture was asked for where the service cannot have it."""
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory) / "cdsp-npu"
            shutil.copytree(ROOT / "third_party/snapdragon-hackintosh/cdsp-npu", folder)
            for patch in sorted((ROOT / "drivers/npu/user/patches").glob("*.patch")):
                subprocess.run(["patch", "-s", "-F", "0", "-d", folder, "-p1", "-i", patch], check=True)
            subprocess.run(["xcrun", "clang++", "-arch", "arm64", "-mmacosx-version-min=27.0", "-O1", "-w", "-std=c++17", "-DACCELERATE_NEW_LAPACK", "-fobjc-arc", "-I", folder, ROOT / "tests/npu/pictures.mm",
                            *(x for f in ("Foundation", "IOSurface", "Accelerate", "IOKit", "CoreFoundation") for x in ("-framework", f)), "-o", f"{directory}/pictures"], check=True)
            self.assertIn("PASS", subprocess.run([f"{directory}/pictures"], check=True, capture_output=True, text=True, timeout=60).stdout)
            asks = [line for f in [*folder.glob("ane_bridge/*.hpp"), *folder.glob("ane_system/*.mm")] for line in f.read_text().splitlines() if re.search(r"\bIOSurfaceLookup\(\w", line)]
        self.assertEqual([line.strip() for line in asks], ["const IOSurfaceRef picture = IOSurfaceLookup(sid);"])


class Shapes(unittest.TestCase):
    """27.3-1.1.3: the analysis of films ended at a network that has three shapes, for the service could not read them and would have calculated the wrong one."""
    SQUARE = dict(w=64, h=64, k=4, n=1)

    @staticmethod
    def packed(text, piece):
        """As Apple packs it: the size of a piece, then for each its size, its packed size and the xz stream."""
        out = b"pbzx" + struct.pack(">Q", piece)
        for at in range(0, len(text), piece):
            part = text[at:at + piece]
            xz = lzma.compress(part)
            xz = xz if len(xz) < len(part) else part
            out += struct.pack(">QQ", len(part), len(xz)) + xz
        return out

    def network(self, folder, name, configurations, inputs=(("x", "y"),), pack=None, joined=False):
        layers = [dict(type="pool", name=f"pool_{a}", bottom=a, top=b, avg_or_max=1, size_x=2, size_y=1, stride_x=2, stride_y=1, pad_l=0, pad_r=0, pad_t=0, pad_b=0,
                       pad_mode=0, pad_fill_mode=0, pad_value=0, top_shape_style=0, average_count_exclude_padding=0, weights={}) for a, b in inputs]
        if joined:                              # one plus the other: that needs the same shape
            layers = [dict(type="elementwise", name="both", bottom=",".join(a for a, _ in inputs), top="y", operation=0, alpha=1, beta=0, fused_relu=0, weights={})]
        net = dict(storage=f"{name}.espresso.weights", format_version=200, layers=layers)
        if configurations is not None:
            net["configurations"] = {k: dict(input_shapes=v) for k, v in configurations.items()}
        shapes = {}
        for a, b in inputs:
            own = self.SQUARE if a == "x" or joined else dict(w=16, h=8, k=4, n=1)
            shapes[a], shapes[b] = own, {**own, "w": own["w"] // 2}
        if joined:
            shapes = {**{a: self.SQUARE for a, _ in inputs}, "y": self.SQUARE}
        text = json.dumps(net, indent=1).encode()
        (folder / f"{name}.espresso.net").write_bytes(pack(text) if pack else text)
        (folder / f"{name}.espresso.shape").write_text(json.dumps(dict(layer_shapes=shapes)))
        (folder / f"{name}.espresso.weights").write_bytes(bytes(8))
        return text

    def test_the_shape_that_is_asked_for(self):
        square = self.SQUARE
        three = {"res_2": dict(x={**square, "w": 32}), "res_0": dict(x=square), "res_1": dict(x={**square, "h": 32})}
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory) / "cdsp-npu"
            shutil.copytree(ROOT / "third_party/snapdragon-hackintosh/cdsp-npu", folder)
            for patch in sorted((ROOT / "drivers/npu/user/patches").glob("*.patch")):
                subprocess.run(["patch", "-s", "-F", "0", "-d", folder, "-p1", "-i", patch], check=True)
            room = Path(directory) / "room"
            room.mkdir()
            text = self.network(room, "plain", three)
            self.network(room, "xz", three, pack=lambda t: self.packed(t, 1 << 20))
            self.network(room, "pieces", three, pack=lambda t: self.packed(t, 200))
            small = dict(w=16, h=8, k=4, n=1)
            self.network(room, "two", {"a": dict(x=square, z=small), "b": dict(x={**square, "h": 32}, z=small)}, (("x", "y"), ("z", "q")))
            self.network(room, "joined", {"a": dict(x=square, z=square), "b": dict(x={**square, "h": 32}, z={**square, "h": 32})}, (("x", ""), ("z", "")), joined=True)
            self.network(room, "width", {"w_128": dict(x={**square, "w": 128}), "w_64": dict(x=square)})
            self.network(room, "none", None)
            self.network(room, "one", {"only": dict(x=square)})
            self.network(room, "unknown", {"a": dict(x=square), "b": dict(other=square)})
            self.network(room, "zero", {"a": dict(x=square), "b": dict(x={**square, "h": 0})})
            self.network(room, "five", {"a": dict(x=square), "b": dict(x={**square, "h": 32, "seq": 2})})
            good = self.packed(text, 1 << 20)
            for name, data in (("cut", good[:-9]), ("long", good + bytes(16)), ("huge", good[:12] + struct.pack(">Q", 1 << 40) + good[20:]), ("empty", b"pbzx")):
                (room / f"{name}.espresso.net").write_bytes(data)
            subprocess.run(["xcrun", "clang++", "-arch", "arm64", "-mmacosx-version-min=27.0", "-O1", "-w", "-std=c++17", "-DACCELERATE_NEW_LAPACK", "-fobjc-arc", "-I", folder, ROOT / "tests/npu/shapes.mm",
                            *(x for f in ("Foundation", "IOSurface", "Accelerate", "IOKit", "CoreFoundation") for x in ("-framework", f)), "-o", f"{directory}/shapes"], check=True)
            self.assertIn("PASS", subprocess.run([f"{directory}/shapes", room], check=True, stdout=subprocess.PIPE, text=True, timeout=120).stdout)
            service = (folder / "ane_system/x1e_aned.mm").read_text()
        calls = re.findall(r"run_espresso_cpu_surface_ids\((.*?)\);", service, re.S)
        self.assertEqual((len(calls), [c for c in calls if not c.endswith("procIdx")]), (4, []))
        self.assertEqual(service.count("prog->esp_plan->other_shapes(procIdx)"), 1)


class Contexts(unittest.TestCase):
    """27.3-1.1.5: 26 of the system's 462 Espresso networks left the service's one context in a state in which 49 others could not be loaded."""
    LEAVES, HIT = ("/System/Library/PrivateFrameworks/VisionCore.framework/Versions/A/Resources/HyperDETR-u8-v1.1.espresso.net",
                   "/System/Library/PrivateFrameworks/CoreHandwriting.framework/Versions/A/Resources/gd.bundle/model.espresso.net")

    def program(self, directory):
        folder = Path(directory) / "cdsp-npu"
        shutil.copytree(ROOT / "third_party/snapdragon-hackintosh/cdsp-npu", folder)
        for patch in sorted((ROOT / "drivers/npu/user/patches").glob("*.patch")):
            subprocess.run(["patch", "-s", "-F", "0", "-d", folder, "-p1", "-i", patch], check=True)
        subprocess.run(["xcrun", "clang++", "-arch", "arm64", "-mmacosx-version-min=27.0", "-O1", "-w", "-std=c++17", "-DACCELERATE_NEW_LAPACK", "-fobjc-arc", "-I", folder, ROOT / "tests/npu/context.mm",
                        *(x for f in ("Foundation", "IOSurface", "Accelerate", "IOKit", "CoreFoundation") for x in ("-framework", f)), "-o", f"{directory}/context"], check=True)
        return f"{directory}/context"

    def test_nobody_hits_another(self):
        with tempfile.TemporaryDirectory() as directory:
            program = self.program(directory)
            self.assertIn("PASS", subprocess.run([program], check=True, stdout=subprocess.PIPE, text=True, timeout=120).stdout)
            if not all(Path(net).is_file() for net in (self.LEAVES, self.HIT)):
                self.skipTest("this macOS has not the two networks")
            self.assertIn("PASS", subprocess.run([program, self.LEAVES, self.HIT], check=True, stdout=subprocess.PIPE, text=True, timeout=120).stdout)


class Rest(unittest.TestCase):
    def test_the_service_ends(self):
        """27.3-0.9.54: told to end, it does, also while it waits for an NPU that is not there yet, and tells the driver."""
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory) / "cdsp-npu"
            shutil.copytree(ROOT / "third_party/snapdragon-hackintosh/cdsp-npu", folder)
            for patch in sorted((ROOT / "drivers/npu/user/patches").glob("*.patch")):
                subprocess.run(["patch", "-s", "-F", "0", "-d", folder, "-p1", "-i", patch], check=True)
            service = (folder / "npud/x1e_npud.c").read_text()
        main = service[service.index("int main(void) {"):]
        order = [main.index(w) for w in ("sigaction(SIGTERM", "while (!g_stop && !(there = ", "if (!there) {\n        tell_driver();\n        return 0;", "while (!g_stop) {", "if (g_stop) tell_driver();", "close(lsock);\n    dsp_job_t sd_job;")]
        self.assertEqual(order, sorted(order))
        self.assertIn('sysctlbyname("debug.surface_npu_end"', service)
        self.assertIn("surface_npu_end, CTLTYPE_INT | CTLFLAG_WR", code("drivers/npu/SurfaceNpu.cpp"))

    def test_the_service_lets_the_npu_go(self):
        """27.3-0.9.38: with nothing to do the module gives back what it wished for, and that comes before our own vote is withdrawn."""
        patches = sorted((ROOT / "drivers/npu/user/patches").glob("*.patch"))
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory) / "cdsp-npu"
            shutil.copytree(ROOT / "third_party/snapdragon-hackintosh/cdsp-npu", folder)
            for patch in patches:
                subprocess.run(["patch", "-s", "-F", "0", "-d", folder, "-p1", "-i", patch], check=True)
            module, service = (folder / "npu_skel.c").read_text(), (folder / "npud/x1e_npud.c").read_text()
        self.assertIn("pool_shutdown();\n        return 0;", module.split("case 12u:")[1])
        gone = module.split("static void hap_power_shutdown(void) {")[1].split("\n}")[0]
        for word in ("X1E_HAP_PWR_SET_HMX", "X1E_HAP_PWR_SET_HVX", "X1E_HAP_PWR_SET_MIPS_BW", "req.raw[0] = 1u;", "req.raw[12] = 1u;"):
            self.assertIn(word, gone)
        rest = service.split("ETIMEDOUT")[1]
        self.assertLess(rest.index("X1E_NPU_SKEL_METHOD_REST"), rest.index("x1e_npu_perf_vote(g_sess, 0, 0)"))
        # Every call that calculates takes the units first.
        for number in (1, 2, 3, 4, 7, 8, 9, 10):
            self.assertIn("pool_init_once();", module.split(f"case {number}u: ")[1].split("\n    case ")[0] if number != 1 else module.split("case 5u: ")[1].split("\n    case ")[0], number)


if __name__ == "__main__":
    unittest.main()
