# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Pages of 16 KB on tables of 4 KB (kernel/patches/surface-desktop/0038): the order in which the four entries of a page are written, with the kernel's own lines."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PATCH = ROOT / "kernel/patches/surface-desktop/0038-pages-of-16-KB-on-tables-of-4-KB.patch"
MODEL = Path(__file__).resolve().with_name("four_entries.cpp")


def after(text, name):
    """What the file NAME looks like with the patch, as far as the patch shows it."""
    part = text[text.index(f"+++ b/{name}\n"):]
    part = part[:part.index("\n--- a/")] if "\n--- a/" in part else part
    return "\n".join(line[1:] for line in part.splitlines()[1:] if line[:1] in " +")


def lines(text):
    source = after(text, "osfmk/arm/pmap/pmap.c")
    write = re.search(r"\n(\t\tif \(\(pte & ~ARM_PTE_COMPRESSED_MASK\) == ARM_PTE_EMPTY\) \{\n.*?)\n\t\} else \{\n\t\t\*ptep = pte;\n", source, re.S)
    enter = re.search(r"/\* pte has been modified by another thread and we hold the wrong PVH lock\. Retry\. \*/\n\t\t\tsuccess = false;\n\t\t\} else \{\n(.*?success = true;)\n", source, re.S)
    if not write or not enter:
        raise ValueError("the patch does not show both places whole")
    return write[1], enter[1]


def model(write, enter):
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / "write.inc").write_text(write + "\n")
        (tmp / "enter.inc").write_text(enter + "\n")
        subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", str(tmp),
                        str(MODEL), "-o", str(tmp / "model")], check=True)
        return subprocess.run([str(tmp / "model")], capture_output=True, text=True, timeout=60)


class FourEntries(unittest.TestCase):
    def test_every_order(self):
        result = model(*lines(PATCH.read_text()))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        print(result.stdout, end="")

    def test_the_model_notices(self):
        """As Apple has it, and with each of the two barriers left out: every one of them has to be found."""
        write, enter = lines(PATCH.read_text())
        barrier = "\t\t__builtin_arm_dmb(DMB_ISH);\n"
        self.assertEqual(write.count(barrier), 1)
        self.assertTrue(write.endswith("\t\t*ptep = pte;"))
        first = write.replace(barrier, "").replace("\n\t\t*ptep = pte;", "").replace("\t\t\t*(ptep + 1)", "\t\t\t*ptep = pte;\n\t\t\t*(ptep + 1)")
        for name, way, says in (("the first entry first", (first, enter), "lost"), ("no barrier before the first entry", (write.replace(barrier, ""), enter), "lost"),
                                ("no barrier after the zeros", (write, re.sub(r"\t*__builtin_arm_dmb\(DMB_ISH\);\n", "", enter)), "before the zeros")):
            with self.subTest(name):
                self.assertNotEqual(way, (write, enter))
                result = model(*way)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(says, result.stdout)


if __name__ == "__main__":
    unittest.main()
