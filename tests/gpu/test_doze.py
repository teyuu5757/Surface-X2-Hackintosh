# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""drivers/gpu/turnip/Doze.h, which has a GPU sleep for a dark display and wakes it for whoever has a job, in every order of the steps (doze.cpp); and whether that test would notice."""
import concurrent.futures
from pathlib import Path
import platform
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
HEADER = ROOT / "drivers/gpu/turnip/Doze.h"

COUNT = "            count(users,1);\n"
LOOKS = "            const bool asleep=read(on),ended=Io::stopped();\n"
LAST = "        if(!read(users) && !Io::busy())return true;\n"
ROUSE = "    void rouse() {store(on,0);Io::wake(&on);}\n"
WAITS = "            if(!waited) {waited=true;count(waiting,1);}\n"
CALL = "    void call() {store(wish,1);Io::wake(&wish);}\n"
LIES = "            Io::arm(&on,Io::belt);\n            if(read(on) && !Io::stopped())Io::sleep();else Io::disarm();\n"
REST = "Io::arm(&wish,ms);if(read(wish))Io::disarm();else Io::sleep();"
# Each of them is a mistake that one could make, and two were in the first version of this (27.3-1.1.14): the end was looked at before the sleep, and who waits was a flag.
FAULTS = {
    "it looks before it is counted": [(COUNT, ""), (LOOKS, LOOKS + COUNT)],
    "it looks at the end first": [(LOOKS, "            const bool ended=Io::stopped(),asleep=read(on);\n")],
    "a flag for who waits": [(WAITS, WAITS.replace("count", "store")), ("                if(waited)count(waiting,~0u);\n", ""), ("        store(on,1);\n", "        store(waiting,0);store(on,1);\n")],
    "it does not look who has it": [(LAST, LAST.replace("!read(users) && ", ""))],
    "it does not look for a job again": [(LAST, LAST.replace(" && !Io::busy()", ""))],
    "it says so only after the look": [("        store(on,1);\n", ""), (LAST, LAST.replace("return true;", "{store(on,1);return true;}"))],
    "it rouses nobody": [(ROUSE, ROUSE.replace("Io::wake(&on);", ""))],
    "it calls before the GPU is awake": [(ROUSE, "    void rouse() {Io::wake(&on);store(on,0);}\n")],
    "it gives up and leaves them asleep": [("        rouse();\n        return false;\n", "        return false;\n")],
    "it lies down without a look": [(LIES, "            Io::arm(&on,Io::belt);Io::sleep();\n")],
    "it looks before it lies down": [(LIES, "            if(read(on) && !Io::stopped()) {Io::arm(&on,Io::belt);Io::sleep();}\n")],
    "nobody knows who waits": [(WAITS, "")],
    "it calls before it is counted": [(WAITS, ""), ("            call();\n", "            call();\n" + WAITS)],
    "it rests and looks before": [(REST, "if(read(wish))return;Io::arm(&wish,ms);Io::sleep();")],
    "it calls without waking": [(CALL, CALL.replace("Io::wake(&wish);", ""))],
    "it wakes without calling": [(CALL, CALL.replace("store(wish,1);", ""))],
    "it does not see who waits": [("        if(wanted())return false;\n", ""), ("        return !wanted();\n", "        return true;\n")],
    "it never lets go": [("                if(ended)release();\n", "")],
}


@unittest.skipUnless(platform.machine() == "arm64", "the change of stacks is written for arm64")
class DozeTests(unittest.TestCase):
    def run_with(self, directory, name, header):
        binary = Path(directory) / name
        subprocess.run(["clang++", "-std=c++20", "-O2", "-Wall", "-Wextra", f'-DDOZE="{header}"', str(HERE / "doze.cpp"), "-o", str(binary)], check=True, capture_output=True, text=True)
        return subprocess.run([str(binary)], capture_output=True, text=True, timeout=300)

    def test_every_order(self):
        with tempfile.TemporaryDirectory() as directory:
            ended = self.run_with(directory, "doze", HEADER)
        print(ended.stdout, end="")
        self.assertEqual(ended.returncode, 0, ended.stdout + ended.stderr)

    def test_it_would_notice(self):
        text = HEADER.read_text()
        with tempfile.TemporaryDirectory() as directory:
            def noticed(numbered):
                number, (name, changes) = numbered
                wrong = text
                for before, after in changes:
                    self.assertEqual(wrong.count(before), 1, (name, before))
                    wrong = wrong.replace(before, after)
                header = Path(directory) / f"Doze{number}.h"
                header.write_text(wrong)
                ended = self.run_with(directory, f"doze{number}", header)
                return name, ended.returncode == 1 and ended.stdout.startswith("doze: ")
            with concurrent.futures.ThreadPoolExecutor(6) as pool:
                missed = [name for name, found in pool.map(noticed, enumerate(FAULTS.items())) if not found]
        self.assertEqual(missed, [])
        print(f"doze: {len(FAULTS)} faults planted, each found")


if __name__ == "__main__":
    unittest.main()
