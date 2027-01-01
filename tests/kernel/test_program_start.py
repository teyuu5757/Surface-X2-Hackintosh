# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""What a program's start no longer has to wait for (kernel/patches/surface-desktop/0041 and 0042)."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PATCHES = ROOT / "kernel/patches/surface-desktop"
PAGER, WORDS = PATCHES / "0041-a-pager-is-found-without-comparing-a-block-with-itself.patch", PATCHES / "0042-debugging-lines-look-at-the-start-line-once.patch"


def after(text):
    """What the patch shows of the files, as they are with it."""
    return "\n".join(line[1:] for line in text[text.index("\n--- a/"):].splitlines() if line[:1] in (" ", "+") and not line.startswith("+++ ")) + "\n"


class ProgramStart(unittest.TestCase):
    def test_pager(self):
        found = re.search(r"^memory_object_t\nshared_region_pager_match\(.*?^}\n", after(PAGER.read_text()), re.S | re.M)
        with tempfile.TemporaryDirectory() as tmp:
            Path(tmp, "match.inc").write_text(found[0])
            subprocess.run(["clang", "-std=gnu17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", tmp,
                            Path(__file__).with_name("pager_match.c"), "-o", f"{tmp}/model"], check=True)
            self.assertIn("as before", subprocess.run([f"{tmp}/model"], check=True, capture_output=True, text=True, timeout=60).stdout)

    def test_words(self):
        """Each word that was searched for while programs run is read by XNU at its start now, in the same file, and has the same default."""
        text = WORDS.read_text()
        gone = re.findall(r'^-.*PE_parse_boot_argn\("([\w-]+)"', text, re.M)
        self.assertEqual(sorted(gone), ["exec-log", "exec-log", "exec-log", "mount-log", "vm-err-log"])
        self.assertNotIn("PE_parse_boot_argn", after(text))
        self.assertEqual(sorted(re.findall(r'^\+(?:static )?TUNABLE\((\w+), (\w+), "([\w-]+)", 0\);', text, re.M)),
                         [("int", "x1e_exec_log", "exec-log"), ("uint32_t", "virt_mount_log", "mount-log"), ("uint32_t", "virt_vm_err_log", "vm-err-log")])
        # The one that two files use is one variable of one type.
        self.assertEqual(len(re.findall(r"extern int x1e_exec_log;", after(text))), 2)
        self.assertIn("if (x1e_exec_log >= 2)", after(text))

    def test_list(self):
        script = (ROOT / "kernel/prepare-kernel.sh").read_text()
        self.assertLess(script.index(PAGER.name), script.index(WORDS.name))


if __name__ == "__main__":
    unittest.main()
