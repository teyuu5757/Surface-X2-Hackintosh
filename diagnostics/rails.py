#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""What the supplies of the power chips are, from the answer of "sudo sysctl -n debug.surface_rails=look" (platform/RailLook.h) in a file or on the standard input.
The names of chips, kinds and modes are read from Linux's tables for older chips and from the device tree of the Surface Laptop 8, which has the same power chips: an
assumption for this machine, not a measurement. L and S are numbered in the order of their blocks."""
import sys

KIND = {0x03: "S", 0x1c: "S", 0x22: "S", 0x04: "L", 0x21: "L", 0x05: "switch", 0x1b: "boost", 0x1f: "boost"}
# 4 and 3 by the table of a sister machine (DSDT, a published sample): it asks for 4 where a part rests and the voltage stays, and for 3 where a switched one may go off.
MODE = {7: "high", 6: "auto", 4: "low", 3: "lowest"}
# Who hangs on them in that device tree.
USED = {"L15B_E0": "speakers, USB repeaters 1.8 V", "L18B_E0": "speakers' bus", "L7B_E0": "USB repeaters 3 V", "L1B_E0": "microphones", "L8B_E0": "sensors' switch", "L2F_E1": "panel's PHY",
        "L4F_E1": "PLLs of the panel's and the Wi-Fi link's PHY", "L1C_E1": "Wi-Fi link's PHY", "L2F_E0": "SSD link's PHY", "L4H_E0": "PLLs of USB and of the SSD link", "L3F_E0": "USB PHY 0",
        "L1H_E0": "USB PHY 1", "L2H_E0": "third USB controller's PHYs (switched off at the start)", "L1F_E1": "reference clocks"}


def rows(text):
    number = {}
    for line in text.splitlines():
        part = line.split()
        if len(part) != 5 or "=" in line:
            continue
        bus, page, kind, state, told = part
        chip, kind, state, told = int(page[:2], 16), int(kind[:2], 16), bytes.fromhex(state), bytes.fromhex(told)
        what = KIND.get(kind, "?")
        key = (bus, chip, what)
        number[key] = number.get(key, 0) + 1
        name = f"{what}{number[key]}{chr(65 + chip) if chip < 26 else chip}_E{bus}"
        yield name, page, told[6] >> 7, state[0] >> 7, MODE.get(told[5] & 7, str(told[5] & 7)), (told[0] | told[1] << 8), USED.get(name, "")


def main(paths):
    text = open(paths[0]).read() if paths else sys.stdin.read()
    print(text.splitlines()[0] if text else "nothing")
    found = list(rows(text))
    for on in (1, 0):
        some = [r for r in found if r[2] == on]
        print(f"== {'on' if on else 'off'}: {len(some)}")
        for name, page, _, there, mode, volts, used in some:
            print(f"  {name:12} {page}  {mode:10} {volts:5} mV  {'' if there == on else 'its state says the opposite; '}{used}")


if __name__ == "__main__":
    main(sys.argv[1:])
