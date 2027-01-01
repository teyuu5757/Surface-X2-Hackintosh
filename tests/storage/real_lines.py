# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Lines of drivers that cannot be compiled here as a whole, for DiskModel.h: the model runs these and has none of its own that could be kinder."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]


def ours(folder, disk=ROOT / "drivers/storage/DiskBoard.h", tunnel=ROOT / "drivers/usb4/TunnelBoard.h"):
    """Whose table a disk's driver need not read, for the disk in the machine and for one behind a cable: disk_ours.inc and tunnel_ours.inc."""
    for name, file in (("disk", disk), ("tunnel", tunnel)):
        found = re.findall(r"^    bool ours\(uint64_t at\) const(?: \{[^\n]*\}|\n    \{\n.*?^    \})\n", file.read_text(), re.S | re.M)
        if len(found) != 1:
            raise ValueError(f"{file.name} has {len(found)} of ours()")
        Path(folder, f"{name}_ours.inc").write_text(found[0])
