# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""What the kernel says of a TCP connection has the length and the places of macOS 27 (kernel/patches/surface-desktop/0043)."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PATCH = ROOT / "kernel/patches/surface-desktop/0043-what-is-said-of-a-tcp-connection-is-16-bytes-longer.patch"
# Measured on macOS 27.2: the places in the message with the details, which has 488 bytes before the description, and in an update, which has 152.
DETAILS = dict(pid=604, local=612, cc_algo=668, pname=684, uuid=748, euuid=764, vuuid=780, fuuid=796, uid=832)
UPDATE = dict(pid=268, cc_algo=332, pname=348, uid=496)


class Statistics(unittest.TestCase):
    def test_places(self):
        text = PATCH.read_text()
        for side, longer in (("+", 16), ("-", 0)):
            shown = "\n".join(line[1:] for line in text[text.index("\n@@ "):].splitlines()[2:] if line[:1] in (" ", side))
            struct = re.search(r"typedef struct nstat_tcp_descriptor \{.*?\n\} nstat_tcp_descriptor;", shown, re.S)[0]
            checks = [f"_Static_assert(sizeof(nstat_tcp_descriptor) == {344 + longer}, \"length\");"]
            if longer:
                checks += [f"_Static_assert({before} + offsetof(nstat_tcp_descriptor, {name}) == {at}, \"{name}\");"
                           for before, places in ((488, DETAILS), (152, UPDATE)) for name, at in places.items()]
            with tempfile.TemporaryDirectory() as tmp:
                source = Path(tmp, "places.c")
                source.write_text("#include <stddef.h>\n#include <stdint.h>\n#include <sys/types.h>\n#include <netinet/in.h>\n#include <uuid/uuid.h>\n"
                                  "typedef struct { uint64_t start, bitmap[2]; } activity_bitmap_t;\nstruct tcp_conn_status { unsigned int probe_activated : 1; };\n"
                                  + struct + "\n" + "\n".join(checks) + "\nint main(void) { return 0; }\n")
                subprocess.run(["clang", "-std=gnu17", "-Wall", "-Werror", "-fsyntax-only", source], check=True)


if __name__ == "__main__":
    unittest.main()
