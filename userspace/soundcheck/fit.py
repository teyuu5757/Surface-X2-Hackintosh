#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-1.2.0. From what SoundCheck has measured to the values of the speakers' sound (drivers/audio/SoundVoice.h), and whether they do what they should. On the Mac; nothing but this file is needed.

  fit.py FIRST [--out VALUES] [--parts 15]     the line for debug.surface_voice_values, and a table of what was measured, wished and made
  fit.py --check FIRST SECOND VALUES           SECOND was measured with VALUES at work: does the difference look like them

How it gets from a measurement to an equaliser. Nothing here is measured at the place where somebody listens; the rules with a star are judgement, not measurement.

  - Both microphones count by their power. Where they differ much, the room or the housing speaks and not the speaker, and the place counts less.
  - A narrow hole is never filled: a lift goes by the response smoothed over an octave and a half, a cut by half an octave.
  * The microphones sit in the same housing, above and beside the speakers. They hear the high tones from the side, and weaker than somebody in front of them, and they hear the low ones from near by. So
    what seems to be missing of low tones is missing in front of it all the more: 0.95 of it is added up to 500 Hz. Further up it is less sure, 0.8 at 1.5 kHz, and nothing is lifted above 5 kHz. What is too much is taken away nearly whole, 0.95 of it up to 5 kHz and
    0.6 above 8 kHz: somebody in front of the machine hears more of it than the microphones, not less.
  * What it aims at is level up to 1 kHz and falls by 1 dB an octave from there.
  - The limits: no lift below 150 Hz, 6 dB at the most anywhere (voice_refuse in hal/Voice.h, and the same in here). If the low tones lack more than that, everything above them is turned down instead, by
    4 dB at the most: that changes the balance and moves no cone further.
  - A low tone that is distorted already in the measurement is not lifted.
  - The new sound is as loud as the old one, as far as the limits let it, and never louder. What is missing is said, and for the comparison the old one is turned down by it, for the louder one of
    two always seems the better one.
  - One side that is louder is turned down to the other, by 3 dB at the most. One that is turned (polarity) is turned back.
"""
import argparse
import math
import random
import re
import sys

LOWSHELF, PEAK, HIGHSHELF, HIGHPASS = 1, 2, 3, 4
CEILINGS = (500, 800, 700)
GRID = [2 * 2 ** (k / 48) for k in range(651)] + [24000, 150, 0]


def coefficients(kind, hz, q, db):
    w = 2 * math.pi * hz / 48000
    c, al, a = math.cos(w), math.sin(w) / (2 * q), 10 ** (db / 40)
    r = 2 * math.sqrt(a) * al
    if kind == HIGHPASS:
        return ((1 + c) / 2, -1 - c, (1 + c) / 2), (1 + al, -2 * c, 1 - al)
    if kind == PEAK:
        return (1 + al * a, -2 * c, 1 - al * a), (1 + al / a, -2 * c, 1 - al / a)
    s = 1 if kind == LOWSHELF else -1
    return ((a * (a + 1 - s * (a - 1) * c + r), s * 2 * a * (a - 1 - s * (a + 1) * c), a * (a + 1 - s * (a - 1) * c - r)),
            (a + 1 + s * (a - 1) * c + r, -s * 2 * (a - 1 + s * (a + 1) * c), a + 1 + s * (a - 1) * c - r))


def turns(grid):
    return [(2 * math.cos(2 * math.pi * hz / 48000), 2 * math.cos(4 * math.pi * hz / 48000)) for hz in grid]


def response(sections, grid):
    """In dB at each place of GRID, which comes from turns()."""
    out = [0.0] * len(grid)
    for section in sections:
        b, d = coefficients(*section)
        b0, b1, b2 = b[0] ** 2 + b[1] ** 2 + b[2] ** 2, b[0] * b[1] + b[1] * b[2], b[0] * b[2]
        d0, d1, d2 = d[0] ** 2 + d[1] ** 2 + d[2] ** 2, d[0] * d[1] + d[1] * d[2], d[0] * d[2]
        for i, (x, y) in enumerate(grid):
            out[i] += 10 * math.log10(max(1e-20, (b0 + x * b1 + y * b2) / (d0 + x * d1 + y * d2)))
    return out


FINE = turns(GRID)


def refuse(numbers):
    """voice_refuse() of hal/Voice.h: 0, or 1 a number out of its limits, 2 more than 6 dB somewhere, 3 a lift below 150 Hz. NUMBERS: of M8VoiceValues, without turn and serial."""
    way, trim, ceiling, old, count, rest = numbers[0:2], numbers[2:4], numbers[4:7], numbers[7], numbers[8], numbers[9:]
    if any(w not in (1, -1) for w in way) or any(not -600 <= t <= 0 for t in trim) or not 100 <= ceiling[0] <= 500 or any(not 200 <= c <= 944 for c in ceiling[1:]):
        return 1
    if not -600 <= old <= 0 or not 0 <= count <= 16 or len(rest) != 5 * count:
        return 1
    sections = [rest[5 * i:5 * i + 5] for i in range(count)]
    for sides, kind, hz, q, db in sections:
        if not 1 <= sides <= 3 or not 1 <= kind <= 4 or not 1000 <= hz <= 160000 or not 300 <= q <= 2000 or not -1200 <= db <= 600:
            return 1
        if (kind == HIGHPASS and (db or q > 1500)) or (db > 0 and hz < 1500):
            return 1
    if any(sum(s[0] & side > 0 for s in sections) > 8 for side in (1, 2)):
        return 1
    places = GRID + [s[2] / 10 for s in sections]
    fine = FINE + turns(places[len(GRID):])
    both = [response([(k, h / 10, q / 1000, g / 100) for sides, k, h, q, g in sections if sides & side], fine) for side in (1, 2)]
    for hz, left, right in zip(places, *both):
        most = max(left, right)
        if most >= 10 * math.log10(3.9446):
            return 2
        if hz <= 150 and most >= 10 * math.log10(1.0005):
            return 3
    return 0


def read(path):
    text = open(path, encoding="utf-8", errors="replace").read()
    if "check done" not in text and "band right" not in text:
        sys.exit(f"{path}: this is no whole measurement")
    bands = {"left": [], "right": []}
    for m in re.finditer(r"^band (left|right) ([\d.]+) (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)$", text, re.M):
        bands[m[1]].append(tuple(float(x) for x in m.groups()[1:]))
    if len(bands["left"]) < 40 or len(bands["left"]) != len(bands["right"]):
        sys.exit(f"{path}: the bands are not all there")
    polarity = re.search(r"^polarity: ([+-][\d.]+) from the tones.*?([+-][\d.]+) from the sweeps.*: (.+)$", text, re.M)
    impulse = re.search(r"impulse ([+-][\d.]+) ([+-][\d.]+)\s+([+-][\d.]+) ([+-][\d.]+)", text)
    lost = [int(x) for x in re.findall(r"(-?\d+)", (re.search(r"^frames lost.*?second time: (.*)$", text, re.M) or [0, ""])[1])]
    tones = {(m[1], m[2].strip()): (m[4], float(m[5])) for m in re.finditer(r"^\s*(\d+)\s+(left |right)\s+(-24)\s+-?[\d.]+\s+(<?)(-?[\d.]+)", text, re.M)}      # second harmonics
    singles = len(re.findall(r"^\s*\d+\s+(?:left |right)\s+-(?:24|34)\s+-?[\d.]+\s+<?-?[\d.]+\s+<?-?[\d.]+", text, re.M))
    dirty = []      # low tones with a harmonic that is clearly there and above a tenth
    for m in re.finditer(r"^\s*(\d+)\s+(left |right)\s+-24\s+(-?[\d.]+)\s+(<?)(-?[\d.]+)\s+(<?)(-?[\d.]+)", text, re.M):
        if int(m[1]) < 400 and any(not sign and float(v) > -20 for sign, v in ((m[4], m[5]), (m[6], m[7]))):
            dirty.append(int(m[1]))
    first = re.search(r"first sound after frames: left (\d+) (\d+)\s+right (\d+) (\d+)", text)
    if first and abs(sum(int(x) for x in first.groups()[:2]) - sum(int(x) for x in first.groups()[2:])) > 120:
        sys.exit(f"{path}: the two sides do not begin together, frames were lost between them: measure again")
    return bands, polarity[3] if polarity else "NOT CLEAR", [float(x) for x in impulse.groups()] if impulse else [1] * 4, lost, max(dirty, default=0), tones, singles


def smooth(hz, values, weights, octaves):
    out = []
    for f in hz:
        ws = [w * math.exp(-0.5 * (math.log2(g / f) / (octaves / 2)) ** 2) + 1e-9 for g, w in zip(hz, weights)]
        out.append(sum(w * v for w, v in zip(ws, values)) / sum(ws))
    return out


def trust(hz, less):
    if less:
        return 0.95 if hz <= 5000 else 0.6 if hz >= 8000 else 0.95 - 0.35 * math.log(hz / 5000) / math.log(1.6)
    for at, t, to, u in ((500, 0.95, 1500, 0.8), (1500, 0.8, 5000, 0.45)):
        if at <= hz < to:
            return t + (u - t) * math.log(hz / at) / math.log(to / at)
    return 0.95 if hz < 500 else 0.45


def wish(rows, zero, clean):
    """What an equaliser should do at each place, and what was heard there; ZERO: the middle of both sides, CLEAN: nothing below it is lifted."""
    hz = [r[0] for r in rows]
    heard = [10 * math.log10((10 ** (r[1] / 10) + 10 ** (r[2] / 10)) / 2) - zero for r in rows]
    weight = [min(1, max(0.1, (r[3] - 3) / 12)) / (1 + ((r[1] - r[2]) / 6) ** 2) for r in rows]
    near, wide = smooth(hz, heard, weight, 0.5), smooth(hz, heard, weight, 1.5)
    want = []
    for f, n, w in zip(hz, near, wide):
        aim = -math.log2(f / 1000) if f > 1000 else 0
        lack = aim - max(n, w - 1)
        want.append(trust(f, lack < 0) * lack)
    lack = max(want[i] for i, f in enumerate(hz) if 180 <= f <= 450)
    less = min(4, max(0, (lack - 6) / 2))
    for i, f in enumerate(hz):
        cap = 0 if f < 150 or f <= clean * 1.1 else 5.8 * min(1, math.log2(f / 150) / math.log2(220 / 150)) if f < 5000 else 0
        want[i] = max(-10, min(cap, want[i] - less))
    return hz, heard, want, weight


def loudness(hz, heard, made):
    """Of music on these speakers: as much in each octave up to 2 kHz, then 3 dB less an octave, as the ear weighs it (A)."""
    def ear(f):
        return 20 * math.log10(12194 ** 2 * f ** 4 / ((f * f + 20.6 ** 2) * math.sqrt((f * f + 107.7 ** 2) * (f * f + 737.9 ** 2)) * (f * f + 12194 ** 2))) + 2
    return 10 * math.log10(sum(10 ** ((h + m + ear(f) - 3 * max(0, math.log2(f / 2000))) / 10) for f, h, m in zip(hz, heard, made)))


def fit(hz, want, weight, seed, clean=0):
    """A high-pass, five peaks and a shelf for the top, by many small random steps that are kept when they are better. The same measurement gives the same values. CLEAN: nothing up to there is lifted."""
    grid, rnd = turns(hz), random.Random(seed)
    importance = [0 if f < 105 else 0.25 if f < 150 else (1.5 if f < 600 else 1 if f < 6000 else 0.6) * (0.3 + w) for f, w in zip(hz, weight)]      # below 150 Hz: lose little
    low = [(i, -0.01 if f <= max(150, clean * 1.1) else 5.9) for i, f in enumerate(GRID) if (i % 6 == 0 and f > 20) or 100 < f < 420 or i > 650]
    coarse = [FINE[i] for i, _ in low]
    limits = [(100, max(300, clean * 1.3)), (0.5, 1.4)] + [(150, 9000), (0.4, 2), (-10, 6)] * 5 + [(4000, 9000), (0.5, 0.9), (-8, 0)]
    best = [150, 0.8, 260, 0.9, 3, 420, 1, 1, 1000, 1, -0.5, 2200, 1, -0.5, 3800, 1, -0.5, 6000, 0.7, -0.5]

    def sections(x):
        return [(HIGHPASS, x[0], x[1], 0)] + [(PEAK, *x[2 + 3 * i:5 + 3 * i]) for i in range(5)] + [(HIGHSHELF, *x[17:20])]

    def cost(x):
        s = sections(x)
        off = sum(k * (r - w) ** 2 for k, r, w in zip(importance, response(s, grid), want))
        return off + 200 * sum(max(0, r - most) for r, (_, most) in zip(response(s, coarse), low))

    have = cost(best)
    steps = 5000
    for n in range(steps):
        size = 0.25 * (1 - n / steps) ** 2 + 0.004
        x = []
        for i, (v, (a, b)) in enumerate(zip(best, limits)):
            if rnd.random() < 0.25:
                v = v + rnd.gauss(0, size) * (b - a) if a < 0 else v * math.exp(rnd.gauss(0, size) * 1.5)
            x.append(min(b, max(a, v)))
        c = cost(x)
        if c < have:
            best, have = x, c
    return sections(best)


def work_out(path, parts, out=sys.stdout):
    bands, verdict, impulse, lost, dirty, _, singles = read(path)
    if len(lost) != 4 or singles != 40:
        sys.exit("this is not the whole measurement: the single tones or the count of lost frames are missing")
    if any(abs(n) > 2 for n in lost):
        sys.exit(f"frames were lost in the measurement ({lost}): measure again")
    # What no equaliser may cover up.
    for name, rows in bands.items():
        heard = [r[3] >= 10 for r in rows if 300 <= r[0] <= 6000]
        if sum(heard) < 0.8 * len(heard):
            sys.exit(f"the {name} side is hardly heard above the noise ({sum(heard)} of {len(heard)} places): no values. Louder, or a quieter room; or this side does not play")
    loud = [sum(r[1] + r[2] for r in rows if 300 <= r[0] <= 4000) / sum(2 for r in rows if 300 <= r[0] <= 4000) for rows in bands.values()]
    if abs(loud[0] - loud[1]) > 8:
        sys.exit(f"the {'right' if loud[0] > loud[1] else 'left'} side is {abs(loud[0] - loud[1]):.0f} dB quieter than the other: that is a fault and no matter for an equaliser. No values")
    middle = [10 ** (v / 10) for side in bands.values() for r in side if 500 <= r[0] <= 2000 for v in r[1:3]]
    zero = 10 * math.log10(sum(middle) / len(middle))
    sides = [wish(bands[s], zero, dirty) for s in ("left", "right")]
    hz = sides[0][0]
    # The same wish for both, and from it each side as far as it differs, 2 dB at the most: more than that is the room.
    mean = [(a + b) / 2 for a, b in zip(sides[0][2], sides[1][2])]
    apart = max(abs(a - b) for a, b, f in zip(sides[0][2], sides[1][2], hz) if 200 <= f <= 6000)
    weight = [(a + b) / 2 for a, b in zip(sides[0][3], sides[1][3])]
    wants = [mean, mean] if apart < 1.5 else [[max(m - 2, min(m + 2, w)) for m, w in zip(mean, side[2])] for side in sides]
    for again in range(2):
        found = [fit(hz, wants[0], weight, 1, dirty)]
        found.append(found[0] if apart < 1.5 else fit(hz, wants[1], weight, 1, dirty))
        # Quieter than the old one, and room left below 6 dB: a little more of everything from 220 Hz on.
        quiet = -sum(loudness(hz, s[1], response(x, turns(hz))) - loudness(hz, s[1], [0] * len(hz)) for s, x in zip(sides, found)) / 2
        up = min(quiet, 5.7 - max(max(w) for w in wants)) if not dirty else 0
        if again or up < 0.3:
            break
        wants = [[w + up * min(1, max(0, math.log2(f / 150) / math.log2(220 / 150))) for f, w in zip(hz, want)] for want in wants]
    for less in range(60):
        rows = []
        for who, sections in ((3, found[0]),) if found[0] is found[1] else ((1, found[0]), (2, found[1])):
            for kind, h, q, db in sections:
                g = round(db * 100 * 0.97 ** less) if db > 0 else round(db * 100)
                if kind == HIGHPASS or abs(g) >= 15:
                    rows += [who, kind, round(h * 10), round(q * 1000), g]
        made = [response([(rows[i + 1], rows[i + 2] / 10, rows[i + 3] / 1000, rows[i + 4] / 100) for i in range(0, len(rows), 5) if rows[i] & side], turns(hz)) for side in (1, 2)]
        # One side louder than the other, and the new louder than the old: both only ever down.
        level = [sum(h * w for h, w, f in zip(s[1], weight, hz) if 300 <= f <= 4000) / sum(w for w, f in zip(weight, hz) if 300 <= f <= 4000) for s in sides]
        trim = [-min(3, max(0, 0.7 * (level[i] - level[1 - i]))) for i in (0, 1)]
        more = [loudness(hz, s[1], [x + t for x in m]) - loudness(hz, s[1], [0] * len(hz)) for s, m, t in zip(sides, made, trim)]
        down = max(0, sum(more) / 2)
        trim = [max(-6, t - down) for t in trim]
        turned = verdict == "ONE IS REVERSED"
        way = [1, 1]
        if turned:
            way[0 if impulse[0] + impulse[1] < 0 < impulse[2] + impulse[3] else 1] = -1
        numbers = way + [round(t * 100) for t in trim] + list(CEILINGS) + [-round(100 * min(6, max(0, down - sum(more) / 2)))] + [len(rows) // 5] + rows
        why = refuse(numbers) or (dirty and max(m[i] for m in made for i, f in enumerate(hz) if f <= dirty * 1.1) > 0.1 and "a lift where it is distorted")
        if not why:
            break
    else:
        sys.exit(f"no values within the limits ({why})")
    print("    Hz   heard left right    wished  equaliser left right", file=out)
    for i, f in enumerate(hz):
        if i % 2 == 0:
            print(f"{f:6.0f}   {sides[0][1][i]:9.1f} {sides[1][1][i]:6.1f}   {wants[0][i]:6.1f} {made[0][i]:12.1f} {made[1][i]:6.1f}", file=out)
    print(f"polarity: {verdict}" + (f": the {'left' if way[0] < 0 else 'right'} side is turned back" if turned else ""), file=out)
    if verdict == "NOT CLEAR":
        print("THE POLARITY IS NOT CLEAR, so nothing is turned: look at the table of the measurement", file=out)
    print(f"trim: left {trim[0]:.1f} dB, right {trim[1]:.1f} dB; of it {down:.1f} so that the new is not louder than the old (reckoned for music: {sum(more) / 2 - down:+.1f} dB; for the comparison the old one is turned down by as much)", file=out)
    print(f"most lift {max(max(m) for m in made):.1f} dB, most cut {min(min(m[i] for i, f in enumerate(hz) if f >= 200) for m in made):.1f} dB from 200 Hz on, {numbers[8]} sections"
          + (f"; no lift up to {dirty * 1.1:.0f} Hz, for {dirty} Hz is distorted" if dirty else ""), file=out)
    return "1 " + " ".join(str(n) for n in [parts] + numbers)


def check(first, second, values, out=sys.stdout):
    a, b = read(first), read(second)
    if any(abs(n) > 2 for n in b[3]):
        sys.exit("frames were lost in the second measurement: again")
    numbers = [int(x) for x in open(values).read().split()][2:]
    if refuse(numbers):
        sys.exit(f"these values are refused ({refuse(numbers)})")
    rows, apart = numbers[9:], ([], [])
    print("    Hz   left: is should   right: is should", file=out)
    hz = [r[0] for r in a[0]["left"]]
    lines = {f: [] for f in hz}
    for side, name in ((1, "left"), (2, "right")):
        should = response([(rows[i + 1], rows[i + 2] / 10, rows[i + 3] / 1000, rows[i + 4] / 100) for i in range(0, len(rows), 5) if rows[i] & side], turns(hz))
        for x, y, s in zip(a[0][name], b[0][name], should):
            s += numbers[1 + side] / 100
            is_ = 10 * math.log10((10 ** (y[1] / 10) + 10 ** (y[2] / 10)) / (10 ** (x[1] / 10) + 10 ** (x[2] / 10)))
            lines[x[0]].append((is_, s))
            if min(x[3], y[3]) >= 12:
                apart[side - 1].append(is_ - s)
    for i, f in enumerate(hz):
        if i % 2 == 0:
            (p, q), (r, s) = lines[f]
            print(f"{f:6.0f}   {p:8.1f} {q:6.1f}   {r:9.1f} {s:6.1f}", file=out)
    off = [math.sqrt(sum(x * x for x in d) / len(d)) if d else 99 for d in apart]
    good = all(o < 1 and len(d) >= 20 for o, d in zip(off, apart))
    alike = b[1] == "THE TWO MOVE ALIKE"
    print(f"off by {off[0]:.2f} dB left and {off[1]:.2f} right (mean square, {len(apart[0])} and {len(apart[1])} places with enough sound): "
          + ("THE EQUALISER DOES WHAT IT SHOULD" if good else "IT DOES NOT DO WHAT IT SHOULD"), file=out)
    print(f"polarity now: {b[1]}", file=out)
    print("second harmonics, before and now (<: in the noise): " + ", ".join(f"{hz} Hz {side} {a[5][hz, side][0]}{a[5][hz, side][1]:.0f} {s}{v:.0f} dB" for (hz, side), (s, v) in b[5].items() if (hz, side) in a[5]), file=out)
    return good and alike


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("files", nargs="+")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--out")
    parser.add_argument("--parts", type=int, default=15)
    args = parser.parse_args()
    if args.check:
        if len(args.files) != 3:
            parser.error("--check FIRST SECOND VALUES")
        sys.exit(0 if check(*args.files) else 1)
    if len(args.files) != 1 or not 0 <= args.parts <= 15:
        parser.error("one measurement, and parts from 0 to 15")
    line = work_out(args.files[0], args.parts)
    print(line)
    if args.out:
        with open(args.out, "w") as f:
            f.write(line + "\n")


if __name__ == "__main__":
    main()
