#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Writes kernel/keep-symbols.exp: the functions and data of the kernel that others use and that are in none of XNU's lists of exports.

    ASKED=/tmp/asked.txt python3 kernel/collection.py ...      # what our drivers ask (kc_build_x1e.py writes it)
    keep-symbols.py KC KERNEL ALL-KPI.EXP ASKED                # KERNEL: linked with nothing taken out

The linker takes out what nobody uses, so that the kernel fits between the extensions of the collection. Apple's extensions may use whatever has a name in
Apple's own kernel; our drivers ask by name. Only names are written, all of them of XNU or ours. If a driver needs another one, the build says "unresolved
symbol"; add it here.
"""
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent


def main(collection, kernel, exports, asked):
    import kc
    sys.path.insert(0, str(Path(kc.DVM) / "scripts"))
    import fileset_kc
    parsed = fileset_kc.Kernelcache(Path(collection).read_bytes())
    apple = {name for name, _, section, _, value in parsed.symbols(parsed.macho("com.apple.kernel")) if section and value}
    lines = subprocess.run(["llvm-nm", kernel], check=True, capture_output=True, text=True).stdout.splitlines()
    ours = {f[2] for f in map(str.split, lines) if len(f) == 3 and f[1] in "TDSBC"}      # global: a list cannot name the others
    exported = {line.split()[-1] for line in Path(exports).read_text().splitlines() if line.strip()}
    keep = sorted(((apple | set(Path(asked).read_text().split())) & ours) - exported)
    head = "# Written by keep-symbols.py: what Apple's extensions and our drivers use of the kernel besides XNU's lists of exports.\n"
    (HERE / "keep-symbols.exp").write_text(head + "".join(name + "\n" for name in keep))
    print(f"{len(apple)} names in Apple's kernel, {len(ours)} in ours, {len(exported)} exported, {len(keep)} to keep besides")


if __name__ == "__main__":
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    main(*sys.argv[1:])
