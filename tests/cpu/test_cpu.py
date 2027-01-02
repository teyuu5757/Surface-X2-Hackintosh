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
    program = f'#include "{HERE}/machine.inc"\n#include "{ROOT}/drivers/cpu/CpuScale.h"\n#include "{ROOT}/drivers/cpu/Scmi.h"\n#include <cstdlib>\n#include <new>\n'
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
        for word in ("SetLevel", "SetLimits"):
            # Once where it is sent; the question about the fast channels names one of them.
            self.assertEqual(source.count("Scmi::" + word), 1 + (word == "SetLevel"), word)
        # A word on the disk before the power processor is asked, and before the first level is set.
        run = source[source.index("void SurfaceCPU::run()"):]
        order = [run.index(word) for word in ("return tell(Skipped", 'dare("ask")', "levels();", 'dare("set")', "prove(0)", 'dare("fast")', "second.open(", "prove(1)", "govern()")]
        self.assertEqual(order, sorted(order))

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
