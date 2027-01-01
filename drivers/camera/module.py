#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.9. Reads a camera module's description as Microsoft's driver package for the Surface has it (com.surface.sensormodule.*.bin): how the
sensor is started, stopped and set for each of its picture sizes. The file belongs to the owner's machine and stays there; nothing of it is in
this repository, and this program only makes the small list that our driver reads.

  module.py FILE                 what is in it
  module.py FILE MODE OUT        the list for one size: lines "address value bytes delay" in hexadecimal

The form was worked out from the files: a header with three parts, a table of names (56 bytes each: number, name of 40, -1, offset, size), the data,
in which one thing refers to another by (how many, number). Every number is checked against the table."""
import struct
import sys
from pathlib import Path


class Module:
    def __init__(self, data):
        self.data = data
        if data[:20] != b"QTI Chromatix Header" or struct.unpack_from("<I", data, 0xA0)[0] != 0xA8:
            raise ValueError("not a module description")
        (_, names, size), (_, self.base, self.size), _ = (struct.unpack_from("<3I", data, 0xA8 + 12 * i) for i in range(3))
        if size % 56 or names + size > len(data) or self.base + self.size > len(data):
            raise ValueError("the parts do not fit")
        self.symbols = {}
        for at in range(names, names + size, 56):
            number, name, mark, offset, length = struct.unpack_from("<I40siII", data, at)
            self.symbols[number] = (name.split(b"\0")[0].decode("ascii"), offset, length)

    def raw(self, number):
        name, offset, length = self.symbols[number]
        if offset + length > self.size:
            raise ValueError(f"{name} {number} is outside of the data")
        return self.data[self.base + offset:self.base + offset + length]

    def words(self, number):
        raw = self.raw(number)
        return struct.unpack(f"<{len(raw) // 4}I", raw[:len(raw) // 4 * 4])

    def named(self, name):
        return [n for n, s in self.symbols.items() if s[0] == name]

    def registers(self, number, count):
        """A list of settings: (address, value, bytes, delay in microseconds)."""
        w = self.words(number)
        if len(w) != 10 * count:
            raise ValueError(f"{self.symbols[number]}: {len(w)} words for {count}")
        for i in range(count):
            _, _, address, many, value, address_bytes, value_bytes, operation, delays, delay = w[10 * i:10 * i + 10]
            if address_bytes != 2 or operation or many < 1 or value_bytes not in (1, 2):
                raise ValueError(f"unexpected kind of setting for {address:#x}: {many} {address_bytes} {value_bytes} {operation}")
            values = self.words(value)
            if len(values) != many:
                raise ValueError("values of another number")
            wait = self.words(delay)[0] if delays else 0
            for k, v in enumerate(values):
                yield address + k * value_bytes, v, value_bytes, wait if k == many - 1 else 0


    def settings(self, number):
        """A whole list: the number of the thing that says how many settings and where."""
        count, where = self.words(number)[-2:]
        return list(self.registers(where, count))

    def modes(self):
        at = self.words(self.named("resolutionData")[0])
        for i, number in enumerate(self.named("resSettings")):
            one = at[63 * i:63 * i + 63]
            stream = self.words(one[6])
            # The colours of the first four dots: measured to be right on both cameras (3 on the front one, 0 on the rear one).
            colours = {0: "BGGR", 1: "GBRG", 2: "GRBG", 3: "RGGB"}[one[4]]
            yield stream[5], stream[6], one[9], one[10], struct.unpack("<d", struct.pack("<2I", one[16], one[17]))[0], colours, number

    def switches(self):
        """How it is started and stopped: the first two lists of one setting each that write the register 0x0100."""
        found = [list(self.registers(n, 1)) for n in self.named("regSetting") if len(self.words(n)) == 10 and self.words(n)[2] == 0x100]
        start, stop = found[0][0], found[1][0]
        if (start[1], stop[1]) != (1, 0):
            raise ValueError("start and stop are not where they were")
        return [start], [stop]


def listing(m, mode):
    width, height, line, frame, rate, colours, number = list(m.modes())[mode]
    start, stop = m.switches()
    yield f"size {width} {height} {line} {frame} {colours}"
    for part, settings in (("init", m.settings(m.named("initSettings")[0])), ("mode", m.settings(number)), ("start", start), ("stop", stop)):
        for address, value, size, wait in settings:
            yield f"{part} {address:04x} {value:x} {size} {wait}"


if __name__ == "__main__":
    module = Module(Path(sys.argv[1]).read_bytes())
    if len(sys.argv) == 4:
        text = "\n".join(listing(module, int(sys.argv[2]))) + "\n"
        Path(sys.argv[3]).write_text(text)
        print(text.splitlines()[0], len(text.splitlines()) - 1, "settings")
    else:
        print(module.raw(module.named("sensorName")[0]).rstrip(b"\0").decode())
        for i, (w, h, line, frame, rate, colours, _) in enumerate(module.modes()):
            print(f"{i}: {w} x {h}, {rate:g} a second, line {line}, frame {frame}, {colours}")
