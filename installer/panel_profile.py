#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-1.1.21. The colour profile of the built-in panel, made from a table of measurements: three primaries, the white and one curve.

  panel_profile.py OUT.icc      the same bytes each time; the one in userspace/color/ is made by this

The numbers are those that Microsoft gives as typical for this model (Surface Pro, 13 inches, OLED), at brightness 3400 of 4095 on a grey of 127, in cd/m2. They are of no single machine.
Nothing else of Microsoft's is here: the profiles that come with Windows are Microsoft's own, and they describe the display after Windows has corrected it, which macOS does not do.

[reckoned from them] The three primaries together are 3.5 % brighter than the white, each of them by nearly as much, so the white decides how much of each there is, and their own numbers only
which colour they have. The greys follow a power of 2.21 to 2.24 from level 15 on, and not the curve of sRGB, which would be 2.7 times as bright at 15; one power is taken for all. At level 7
the panel is darker than that, 0.16 instead of 0.24 cd/m2.
[inferred] That these are the panel's own colours, without a correction: red, green and blue are within 0.006 of what the panel says of itself (EDID)."""
import math
from pathlib import Path
import struct
import sys

NAME = "Surface Pro 13 OLED"
RIGHTS = "Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors. BSD-2-Clause-Patent."
PRIMARIES = ((352.3665, 162.8854, 0.1985), (160.2473, 464.7110, 26.7731), (116.5661, 33.3248, 676.3884))      # X, Y, Z of red, green and blue at 255
BLACK = (0.0211, 0.0240, 0.0414)
GREYS = {7: (0.1509, 0.1596, 0.1632), 15: (1.1192, 1.1655, 1.2598), 23: (2.8758, 2.9848, 3.1906), 35: (7.3753, 7.7086, 8.0942), 51: (17.2441, 18.0720, 19.0222),
         87: (55.7546, 58.5621, 62.4580), 151: (188.7338, 198.1478, 211.7070), 203: (366.2109, 383.8583, 410.8682), 223: (453.2671, 474.8864, 507.7936),
         255: (610.1627, 638.7697, 685.3620)}
WHITE = GREYS[255]
D50 = (0xf6d6, 0x10000, 0xd32d)                                 # as every profile has it, in 65536ths
BRADFORD = ((0.8951, 0.2664, -0.1614), (-0.7502, 1.7135, 0.0367), (0.0389, -0.0685, 1.0296))


def inverse(m):
    (a, b, c), (d, e, f), (g, h, i) = m
    k = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g)
    return ((e * i - f * h) / k, (c * h - b * i) / k, (b * f - c * e) / k), ((f * g - d * i) / k, (a * i - c * g) / k, (c * d - a * f) / k), \
           ((d * h - e * g) / k, (b * g - a * h) / k, (a * e - b * d) / k)


def times(m, v):
    return tuple(sum(x * y for x, y in zip(row, v)) for row in m)


def product(m, n):
    return tuple(zip(*(times(m, column) for column in zip(*n))))


def power():
    """One power for the greys from 15 to 223, by the smallest squares of the logarithms. Level 7 is left out: a tenth of a cd/m2 that the black already has a part in."""
    points = [(math.log(level / 255), math.log((v[1] - BLACK[1]) / (WHITE[1] - BLACK[1]))) for level, v in GREYS.items() if 7 < level < 255]
    return sum(x * y for x, y in points) / sum(x * x for x, _ in points)


def adaptation():
    """From the measured white to D50, by Bradford."""
    here = times(BRADFORD, tuple(v / WHITE[1] for v in WHITE))
    there = times(BRADFORD, tuple(v / 65536 for v in D50))
    return product(inverse(BRADFORD), product(tuple(tuple(there[i] / here[i] if i == k else 0.0 for k in range(3)) for i in range(3)), BRADFORD))


def colorants():
    """Red, green and blue as the profile has them, in 65536ths: in the amounts that make the white, and adapted. Their sum is D50 to the last digit."""
    columns = [[c - b for c, b in zip(p, BLACK)] for p in PRIMARIES]
    amounts = times(inverse(tuple(zip(*columns))), tuple(w - b for w, b in zip(WHITE, BLACK)))
    scaled = [tuple(c * a / (WHITE[1] - BLACK[1]) for c in column) for column, a in zip(columns, amounts)]
    chad = adaptation()
    out = [[round(v * 65536) for v in times(chad, column)] for column in scaled]
    for k in range(3):                                          # the rounding, and the black in the white: into the largest of the three
        largest = max(range(3), key=lambda i: out[i][k])
        out[largest][k] += D50[k] - sum(column[k] for column in out)
    return out


def words(text):
    data = text.encode("utf-16-be")
    return b"mluc" + struct.pack(">IIIHHII", 0, 1, 12, 0x656e, 0x5553, len(data), 28) + data         # en US


def xyz(v):
    return b"XYZ " + struct.pack(">Iiii", 0, *v)


def profile():
    curve = b"para" + struct.pack(">IHHi", 0, 0, 0, round(power() * 65536))
    red, green, blue = colorants()
    chad = b"sf32" + struct.pack(">I9i", 0, *(round(v * 65536) for row in adaptation() for v in row))
    tags = [(b"desc", words(NAME)), (b"cprt", words(RIGHTS)), (b"wtpt", xyz(D50)), (b"chad", chad), (b"rXYZ", xyz(red)), (b"gXYZ", xyz(green)), (b"bXYZ", xyz(blue)),
            (b"rTRC", curve), (b"gTRC", curve), (b"bTRC", curve), (b"lumi", xyz((0, round(WHITE[1] * 65536), 0)))]
    at, body, table, places = 128 + 4 + 12 * len(tags), b"", b"", {}
    for name, data in tags:
        if data not in places:                                  # the three curves are one
            places[data] = at + len(body)
            body += data + bytes(-len(data) % 4)
        table += name + struct.pack(">II", places[data], len(data))
    size = at + len(body)
    # Version 4.3, a display, RGB to XYZ; a fixed date, no maker, no model and no number of a device. The profile's own number is left out, as in Apple's: `sips --verify` takes the right one
    # (ICC.1, 7.2.18; ColorSync reckons the same) for a wrong one.
    head = struct.pack(">I4sI4s4s4s6H4s4sIIIQI3i", size, bytes(4), 0x04300000, b"mntr", b"RGB ", b"XYZ ", 2027, 1, 3, 0, 0, 0, b"acsp", b"APPL", 0, 0, 0, 0, 0, *D50)
    return head + bytes(48) + struct.pack(">I", len(tags)) + table + body


if __name__ == "__main__":
    Path(sys.argv[1]).write_bytes(profile())
    print(f"{sys.argv[1]}: a power of {power():.3f}")
