# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
KERNEL = ROOT / "build/surface-m5/26C60/kernel-surface-m5.macho"
COLLECTION = ROOT / "build/surface-m5/26C60/storage-urs1-sam/m5.kc"


def host(source, *args, include=HERE):
    with tempfile.TemporaryDirectory() as directory:
        binary = Path(directory) / "host"
        subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-Wno-unused-private-field", "-fsanitize=address,undefined",
                        "-fno-sanitize-recover=all", "-I", str(include), "-x", "c++", str(source), "-o", str(binary)], check=True)
        return subprocess.run([str(binary), *args], check=True, stdout=subprocess.PIPE, text=True).stdout


def driver_program():
    """SurfaceCPU.cpp itself, with machine.inc for its includes and for the loop that needs a real core."""
    source = (ROOT / "drivers/cpu/SurfaceCPU.cpp").read_text()
    body = source[source.index("static constexpr unsigned recountAt"):]
    measure = body[body.index("// On the core itself, with interrupts off"):body.index("bool SurfaceCPU::mark(")]
    body = body.replace(measure, "").replace("private:", "public:").replace('__asm__ volatile("mrs %0, cntfrq_el0" : "=r"(hz));', "hz = 19200000;")
    body = re.sub(r'__asm__ volatile\("dsb sy".*?;', "", body)
    program = f'#include "{HERE}/machine.inc"\n#include "{ROOT}/drivers/cpu/CpuScale.h"\n#include "{ROOT}/drivers/cpu/Scmi.h"\n#include "{ROOT}/drivers/cpu/IdleClock.h"\n#include "{ROOT}/drivers/cpu/BackWork.h"\n#include <cstdlib>\n#include <new>\n'
    program += re.sub(r'#include <.*|extern "C" void sched.*', "", (ROOT / "drivers/cpu/CorePick.h").read_text()).replace("#pragma once", "")
    program += re.sub(r'#include <.*', "", (ROOT / "drivers/cpu/QuietNote.h").read_text()).replace("#pragma once", "")
    return program + body + "\nstatic void *workBase;\n" + (HERE / "machine_main.inc").read_text()


class CpuTests(unittest.TestCase):
    def test_questions(self):
        print(host(HERE / "scmi.cpp"), end="")

    def test_cache(self):
        print(host(HERE / "cache.cpp"), end="")

    def test_levels(self):
        print(host(HERE / "scale.cpp"), end="")

    def test_idle_clock(self):
        """Cores of a group that go idle and come back in the same moment, in every order (idle.cpp)."""
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "idle"
            subprocess.run(["clang++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-deprecated-declarations", str(HERE / "idle.cpp"), "-o", str(binary)], check=True)
            said = subprocess.run([str(binary)], check=True, stdout=subprocess.PIPE, text=True, timeout=60).stdout
            self.assertIn("idle clock: ok", said)
            print(said.splitlines()[0])
            # Real threads, an end and a new beginning again and again, with a tool that finds memory that two use at once.
            subprocess.run(["clang++", "-std=c++17", "-O1", "-w", "-DTHREADS", "-fsanitize=thread", str(HERE / "idle.cpp"), "-o", str(binary)], check=True)
            self.assertIn("idle clock: ok", subprocess.run([str(binary)], check=True, stdout=subprocess.PIPE, text=True, timeout=60).stdout)
        # What the scheduler's calls do not do: in the driver's part of them there is nothing but the two headers' own, and in those nothing that waits, allocates or writes to the journal.
        driver = (ROOT / "drivers/cpu/SurfaceCPU.cpp").read_text()
        bodies = [driver[driver.index(f"void SurfaceCPU::{name}("):].split("\n}\n")[0].split("\n{\n")[1] for name in ("changed", "updated")]
        self.assertEqual([set(re.findall(r"(\w+(?:\(|\.))", body)) for body in bodies],
                         [{"__atomic_load_n(", "if (".replace(" ", ""), "drop.", "back.", "changed(", "behindOthers("} - {"if("}, {"__atomic_load_n(", "drop.", "back.", "changed(", "behindOthers("}])
        bells = driver[driver.index("struct Bells {"):driver.index("struct Still {")]
        self.assertEqual(bells.count("->set("), 2)
        header = re.sub(r"//.*", "", (ROOT / "drivers/cpu/IdleClock.h").read_text() + (ROOT / "drivers/cpu/BackWork.h").read_text()).replace("__atomic_thread_fence", "")
        for word in ("IODelay", "IOSleep", "IOLock", "IOLog", "line(", "new ", "alloc", "thread_"):
            self.assertNotIn(word, header + re.sub(r"//.*", "", bells), word)

    def test_back_work(self):
        """What threads in the background had of a core (back.cpp), and the same with a tool that finds memory that two use at once."""
        with tempfile.TemporaryDirectory() as directory:
            for flags in (["-O2", "-Wall", "-Wextra", "-Werror"], ["-O1", "-fsanitize=thread"]):
                subprocess.run(["clang++", "-std=c++17", *flags, str(HERE / "back.cpp"), "-o", f"{directory}/back"], check=True)
                self.assertIn("background: ok", subprocess.run([f"{directory}/back"], check=True, stdout=subprocess.PIPE, text=True, timeout=60).stdout)

    def test_call_trial(self):
        """The emulator's test of the scheduler's call (call_trial.py) still finds its places in the driver and in the collection, and its mistake is the one of 27.3-1.1.14."""
        sys.path.insert(0, str(HERE))
        import call_trial
        good, null = call_trial.driver("good"), call_trial.driver("null")
        self.assertEqual(good.replace("}, this) == KERN_SUCCESS;", "}, nullptr) == KERN_SUCCESS;"), null)
        self.assertIn("CallTrial.cpp", call_trial.collection())
        # No call to another core without a parameter, anywhere in the driver: the kernel stops for it.
        calls = re.findall(r"cpu_xcall\((?:[^()]|\((?:[^()]|\((?:[^()]|\([^()]*\))*\))*\))*\)", good)
        self.assertEqual(len(calls), 3)
        for call in calls:
            self.assertNotRegex(call, r",\s*(nullptr|NULL|0)\)$")

    def test_switches(self):
        """No driver brings a permanent sysctl: SYSCTL_INT and its like make one, and the kernel ends itself when it comes after the start (27.3-0.7.6)."""
        for folder in ("drivers", "platform", "diagnostics"):
            for file in (ROOT / folder).rglob("*"):
                if file.suffix in (".h", ".cpp", ".c", ".inc") and file.name != "surface_m4.inc":        # that is part of the kernel's core
                    text = re.sub(r"//.*", "", file.read_text(errors="replace"))
                    self.assertIsNone(re.search(r"\bSYSCTL_(INT|UINT|QUAD|STRING|OPAQUE|STRUCT|PROC|OID|NODE)\(_", text), file)

    def test_program_start(self):
        """What the kernel says when a program is started (kernel/patches/surface-desktop/0044): its own lines, on a few words of the kernel."""
        patch = (ROOT / "kernel/patches/surface-desktop/0044-a-program-that-is-started-says-so.patch").read_text()
        added = [line[1:] for line in patch.split("\n") if line.startswith("+") and not line.startswith("+++")]
        begin = added.index("surface_clock_program(void)")
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "start.c"
            source.write_text("""#include <assert.h>
#include <stdint.h>
enum { BASEPRI_DEFAULT = 31 };
typedef void *event_t;
static struct thread { int sched_pri; } me;
static struct thread *current_thread(void) { return &me; }
static volatile uint32_t surface_clock_slow, surface_clock_wanted;
static int woken;
#define os_atomic_or(p, v, order) (*(p) |= (v))
static void thread_wakeup(event_t e) { assert(e == (event_t)&surface_clock_wanted); ++woken; }
static void
""" + "\n".join(added[begin:added.index("\tthread_wakeup((event_t)&surface_clock_wanted);", begin) + 1] + ["}"]) + """
int main(void)
{
    me.sched_pri = 31; surface_clock_program(); assert(!woken && !surface_clock_wanted);                /* no clock is low, or there is no driver */
    surface_clock_slow = 0xfc0; me.sched_pri = 4; surface_clock_program(); assert(!woken);              /* in the background */
    me.sched_pri = 31; surface_clock_wanted = 1; surface_clock_program(); assert(woken == 1 && surface_clock_wanted == (1u | 1u << 31));
    return 0;
}
""")
            subprocess.run(["clang", "-Wall", "-Wextra", "-Werror", source, "-o", Path(directory) / "start"], check=True)
            subprocess.run([Path(directory) / "start"], check=True)
        self.assertIn("0044-a-program-that-is-started-says-so.patch", (ROOT / "kernel/prepare-kernel.sh").read_text())

    def test_memory(self):
        """How fast the memory is to be; the packets are upstream's C."""
        with tempfile.TemporaryDirectory() as directory:
            binary = f"{directory}/memory"
            subprocess.run(["clang", "-c", ROOT / "third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomRpmh.c", "-o", f"{directory}/rpmh.o"], check=True)
            subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            HERE / "memory.cpp", f"{directory}/rpmh.o", "-o", binary], check=True)
            print(subprocess.run([binary], check=True, stdout=subprocess.PIPE, text=True).stdout, end="")

    def test_unused(self):
        """What the firmware has left on for nobody: only these registers, only their bits, once."""
        with tempfile.TemporaryDirectory() as directory:
            binary = f"{directory}/unused"
            subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            HERE / "unused.cpp", "-o", binary], check=True)
            print(subprocess.run([binary], check=True, stdout=subprocess.PIPE, text=True).stdout, end="")

    def test_driver(self):
        """And its lines are those that the decoder knows."""
        sys.path.insert(0, str(ROOT / "diagnostics"))
        import report
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "driver.cpp"
            source.write_text(driver_program())
            said = host(source, "lines").splitlines()
        print(said[-1])
        lines = [line for line in said if line.startswith("Surface M61 ")]
        self.assertGreater(len(lines), 30)
        for line in lines:
            self.assertIsNotNone(report.decode(line), line)
        self.assertEqual({line.split()[2] for line in lines}, {"cpu", "cpuplace", "cpucache", "cpumode", "cpuclock", "cpudomain", "cpulimits", "cpulevels",
                                                               "cpufeatures", "cputrial", "cpufast", "cpuruns", "cpumoves", "cpugov", "cputime", "memclock", "memswitch", "cpucachewake"})

    def test_numbers(self):
        """The messages by their numbers in Linux's scmi/perf.c, the places by glymur.dtsi and mahua.dtsi."""
        source = "\n".join(re.sub(r"//.*", "", (ROOT / "drivers/cpu" / name).read_text()) for name in ("Scmi.h", "SurfaceCPU.cpp"))
        asks, = re.findall(r"enum Ask : unsigned \{([^}]*)\}", source)
        self.assertEqual({n: int(v) for n, v in re.findall(r"(\w+) = (\d+)", asks)},
                         dict(Version=0, Protocol=1, Domain=3, Levels=4, SetLimits=5, Limits=6, SetLevel=7, Level=8, Fast=11))
        self.assertEqual(set(re.findall(r"0x[0-9a-f]{8}\b", source)), {"0x81e08600", "0x19980000", "0x361c8000", "0x1a980000"})
        self.assertNotIn("msr ", source)
        # The first cluster's own words are four bytes each in the page of the mailbox, as the firmware has named them, and neither page is near the block with the limits for the power.
        self.assertIn("first = Scmi::mailbox;", source)
        words, = re.findall(r"level = (0x[0-9a-f]+), bell = (0x[0-9a-f]+);", source)
        self.assertEqual([0x19980000 + int(w, 16) for w in words], [429392152, 429392156])
        for page in (0x19980000, 0x1a980000):
            self.assertTrue(page + 0x1000 <= 0x0ef3b000 or page >= 0x0ef3f000)
        for word in ("SetLevel", "SetLimits"):
            # Once where it is sent; the two questions about the fast channels name one of them.
            self.assertEqual(source.count("Scmi::" + word), 1 + 2 * (word == "SetLevel"), word)
        # A word on the disk before the power processor is asked, and before the first level is set.
        run = source[source.index("void SurfaceCPU::run()"):]
        order = [run.index(word) for word in ("return tell(Skipped", 'dare("ask")', "levels();", 'dare("set")', "prove(0)", 'dare("fast")', "second.open(", "prove(1)", "govern()")]
        self.assertEqual(order, sorted(order))

    @unittest.skipUnless(KERNEL.is_file() and COLLECTION.is_file(), "needs the linked kernel and its collection")
    def test_call(self):
        """The scheduler's call (IdleClock.h): the kernel's signature for it, its place in the table, and that ours has the same. One that does not fit ends the kernel at the next change of a thread."""
        sys.path.insert(0, str(ROOT / "tests/kernel"))
        import test_hooks
        table = {name: int(at, 16) for at, _, name in (line.split() for line in subprocess.check_output(["nm", KERNEL], text=True).splitlines() if len(line.split()) == 3)}

        def code(name, size):
            at = table[name]
            return subprocess.check_output(["xcrun", "llvm-objdump", "-d", "--no-show-raw-insn", f"--start-address={at}", f"--stop-address={at + size}", KERNEL], text=True)
        # The type, from the kernel's own headers, as the compiler signs it.
        event, = re.findall(r"typedef enum perfcontrol_event \{.*?\} perfcontrol_event;", (ROOT / "refs/xnu-12377/osfmk/kern/kern_types.h").read_text(), re.S)
        header = (ROOT / "refs/xnu-12377/osfmk/arm/machine_routines.h").read_text()
        call, = re.findall(r"typedef void \(\*sched_perfcontrol_csw_t\)\(.*?\);", header, re.S)
        update, = re.findall(r"typedef void \(\*sched_perfcontrol_state_update_t\)\(.*?\);", header, re.S)
        about, = re.findall(r"struct perfcontrol_thread_data \{.*?\n\};", header, re.S)
        classes, = re.findall(r"typedef enum perfcontrol_class \{.*?\} perfcontrol_class_t;", (ROOT / "refs/xnu-12377/osfmk/kern/kern_types.h").read_text(), re.S)
        fields, = re.findall(r"struct sched_perfcontrol_callbacks \{(.*?)\n\};", header, re.S)
        names = re.findall(r"(\w+);", re.sub(r"/\*.*?\*/", "", fields, flags=re.S))
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "type.c"
            source.write_text("#include <stdint.h>\n#include <stddef.h>\nstruct perfcontrol_cpu_counters; typedef void *perfcontrol_state_t; typedef uint64_t perfcontrol_thread_flags_mask_t;\n" + event + "\n" + classes + "\n" + about + "\n" + call + "\n" + update +
                              "\nunsigned long type(void) { return __builtin_ptrauth_type_discriminator(sched_perfcontrol_csw_t); }\n"
                              "unsigned long second(void) { return __builtin_ptrauth_type_discriminator(sched_perfcontrol_state_update_t); }\n"
                              "unsigned long place(void) { return 0x1000 + offsetof(struct perfcontrol_thread_data, perfctl_class); }\n")
            text = subprocess.run(["xcrun", "clang", "-target", "arm64e-apple-macos14", "-fptrauth-intrinsics", "-fptrauth-calls", "-O1", "-S", "-o", "-", source], check=True, stdout=subprocess.PIPE, text=True).stdout
        kind, second, place = (int(n) for n in re.findall(r"mov\s+w0, #(\d+)", text))
        # The kernel's last call in there is this one, and it takes it from the tenth place of the table.
        switch = code("_machine_switch_perfcontrol_context", 79 * 4)
        self.assertEqual(int(re.findall(r"mov\s+x17, #(0x[0-9a-f]+).*\n.*blraa\s+x\d+, x17", switch)[-1], 16), kind)
        self.assertEqual(names.index("csw"), 9)
        self.assertIn("[x0, #0x48]", code("_sched_perfcontrol_register_callbacks", 500))
        # It reads nothing there that this processor does not have.
        self.assertEqual(set(re.findall(r"mrs\s+x\d+, (\w+)", switch)), {"TPIDR_EL1"})
        # And in our driver: that number, and then the signature by the key for functions.
        words = test_hooks.words(COLLECTION.read_bytes(), "org.surfacedarwin.driver.SurfaceCPU")
        for number, name in (kind, b"surface_idle_clock"), (second, b"surface_background"):
            sign = [i for i, w in enumerate(words) if w == 0xd2800011 | number << 5]
            self.assertTrue(sign, "the collection has an older driver" if name not in COLLECTION.read_bytes() else "not signed for this call")
            self.assertTrue(any(w & 0xfffffc00 == 0xdac10000 and w >> 5 & 31 == 17 for i in sign for w in words[i:i + 6]))
        # The second call, for a thread that goes on (BackWork.h): the same, from the place behind the first. And where the class of a thread is.
        update = code("_machine_switch_perfcontrol_state_update", 200)
        self.assertEqual(int(re.findall(r"mov\s+x17, #(0x[0-9a-f]+).*\n.*blraa\s+x\d+, x17", update)[-1], 16), second)
        self.assertEqual((names.index("state_update"), place), (10, 0x1004))

    @unittest.skipUnless(KERNEL.is_file(), "needs the linked kernel")
    def test_account(self):
        """RECOUNT is where the kernel's own processor_cpu_load_info() finds the account of a core."""
        table = {name: int(at, 16) for at, _, name in (line.split() for line in subprocess.check_output(["nm", KERNEL], text=True).splitlines()
                                                        if len(line.split()) == 3)}
        self.assertIn("_processor_array", table)
        start = table["_processor_cpu_load_info"]
        code = subprocess.check_output(["xcrun", "llvm-objdump", "-d", f"--start-address={start}", f"--stop-address={start+64}", KERNEL], text=True)
        found, = re.findall(r"add\s+x0, x0, #(0x[0-9a-f]+)", code)
        self.assertIn("<_recount_processor_usage>", code)
        mine, = re.findall(r"recountAt = (0x[0-9a-f]+);", (ROOT / "drivers/cpu/SurfaceCPU.cpp").read_text())
        self.assertEqual(int(mine, 16), int(found, 16))


if __name__ == "__main__":
    unittest.main()
