#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The format scenes of native_test.m, summed in exact arithmetic.

A format scene draws the blending scene into a texture of the format and then
copies that texture, texel for texel, into a BGRA8 target. Here the same is
done with real numbers and one rounding to the nearest code wherever a value is
stored in eight bits. For RGBA8 nothing but that rounding happens, and both the
CPU's renderer and the GPU must give exactly this sum: that is the check of
the sum itself. For the two sRGB formats a renderer may round the conversion
its own way, and this says how far each picture is from the sum.

    srgb_check.py DIRECTORY [--first N]

DIRECTORY holds the 256x256 pictures of a run, as "<part>-0-<scene>.raw" or
"img<k>-<part>-0-<scene>.raw"; N is the scene number of the first format
(15 since rc14, 14 in rc13). One line of JSON per picture.
"""
import json
import re
import sys
from pathlib import Path

W = H = 256
TEX = 64


def encode(x):
    return 12.92*x if x <= 0.0031308 else 1.055*x**(1/2.4)-0.055


def decode(x):
    return x/12.92 if x <= 0.04045 else ((x+0.055)/1.055)**2.4


def code(x):
    return max(0, min(255, int(x*255+0.5)))


def texel(x, y):
    """native_test.m texel(): red, green, blue, alpha as codes, premultiplied."""
    r, g, b = (x*4+y) & 255, (y*4+x*2) & 255, (x*y+17) & 255
    a = 255 if (x//8+y//8) & 1 else 128
    return r*a//255, g*a//255, b*a//255, a


def ideal(srgb):
    """The target's codes (red, green, blue, alpha) for every pixel."""
    store = (lambda v: code(encode(v))) if srgb else code
    load = (lambda c: decode(c/255)) if srgb else (lambda c: c/255)
    clear = tuple(store(c/255) for c in (51, 102, 153))+(255,)
    image = [[clear]*W for _ in range(H)]

    def flat(x0, y0, x1, y1, r, g, b):
        value = (store(r/255), store(g/255), store(b/255), 255)
        for y in range(max(0, y0), min(H, y1)):
            row = image[y] = list(image[y])
            for x in range(max(0, x0), min(W, x1)):
                row[x] = value

    def texels(x0, y0, blend):
        for y in range(y0, y0+TEX):
            row = image[y] = list(image[y])
            for x in range(x0, x0+TEX):
                r, g, b, a = texel(x-x0, y-y0)
                if blend:
                    d = row[x]
                    rest = 1-a/255
                    row[x] = tuple(store(s/255+load(c)*rest) for s, c in zip((r, g, b), d[:3]))+(code(a/255+d[3]/255*rest),)
                else:
                    row[x] = (store(r/255), store(g/255), store(b/255), a)

    flat(8, 8, W//2, H//2, 255, 0, 0)
    flat(W//2, H//2, W-8, H-8, 0, 255, 0)
    flat(0, H-3, W, H, 0, 0, 255)
    flat(W-1, 0, W, H, 255, 255, 0)
    flat(W//4, H//4, W//4+97, H//4+53, 34, 68, 136)
    for i in range(12):
        flat(16+i*(W//13), H//2-20, 17+i*(W//13)+i, H//2+i, 17*i, 255-17*i, 119)
    texels(24, 24, False)
    texels(W-TEX-9, H-TEX-11, False)
    texels(40, 40, True)
    texels(W//2-32, H//2-32, True)
    texels(W-TEX-40, 8, True)
    # The second pass: every texel read as the format gives it, stored as BGRA8.
    return [[tuple(code(load(c)) for c in p[:3])+(p[3],) for p in row] for row in image]


def compare(path, want):
    data = path.read_bytes()
    if len(data) != W*H*4:
        return None
    different = largest = two = 0
    for y in range(H):
        for x in range(W):
            b, g, r, a = data[4*(y*W+x):4*(y*W+x)+4]
            worst = max(abs(p-q) for p, q in zip((r, g, b, a), want[y][x]))
            different += worst > 0
            two += worst >= 2
            largest = max(largest, worst)
    return dict(different=different, largest=largest, two_or_more=two)


def main(argv):
    first = int(argv[argv.index("--first")+1]) if "--first" in argv else 15
    directory = Path(argv[1])
    scenes = {first: ("bgra8-srgb", True), first+1: ("rgba8", False), first+2: ("rgba8-srgb", True)}
    sums = {True: ideal(True), False: ideal(False)}
    rows = []
    for path in sorted(directory.glob("*.raw")):
        m = re.fullmatch(r"(?:img[0-9]-)?([a-z-]+?)-0-([0-9]{1,2})\.raw", path.name)
        if not m or int(m[2]) not in scenes:
            continue
        name, srgb = scenes[int(m[2])]
        row = compare(path, sums[srgb])
        if row:
            rows.append(dict(part=m[1], scene=name, **row))
            print(json.dumps(rows[-1], sort_keys=True))
    return rows


if __name__ == "__main__":
    main(sys.argv)
