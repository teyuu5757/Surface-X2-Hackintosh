# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.9.3: kernel/patches/surface-desktop/0010, the part that a Mac can run."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PATCH = ROOT / "kernel/patches/surface-desktop/0010-all-cores-check-a-signed-file.patch"


class SignedFile(unittest.TestCase):
    def test_all_cores(self):
        added = "\n".join(l[1:] for l in PATCH.read_text().splitlines() if l.startswith("+") and not l.startswith("+++"))
        body = added[added.index("#define CS_NATIVE4K_PIECE"):added.rindex("\t{\n\t\tstruct cs_native4k_job job = {")]
        # The kernel's own declarations are the stand-ins' here.
        body = re.sub(r"/\* osfmk/kern/thread\.h.*?\*/\n(extern [^\n]*\n)+", "", body, flags=re.S)
        for word in ("os_atomic_cmpxchg(&job->error, 0, error", "IO_NOAUTH, kernproc", "bcmp(expected, digest, md->cs_size)"):
            self.assertIn(word, body)
        with tempfile.TemporaryDirectory() as work:
            (Path(work) / "body.inc").write_text(body)
            for flags in (["-fsanitize=address,undefined", "-fno-sanitize-recover=all"], ["-fsanitize=thread"]):
                exe = Path(work) / "test"
                subprocess.run(["clang", "-std=gnu17", "-O2", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-Wno-deprecated-declarations", *flags, "-I", work,
                                str(ROOT / "tests/kernel/signed_file.c"), "-o", str(exe)], check=True)
                subprocess.run([str(exe), str(Path(work) / "file")], check=True, timeout=300)


if __name__ == "__main__":
    unittest.main()
