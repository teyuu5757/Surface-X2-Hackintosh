#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Why frames came late while SurfaceDrag moved its window (27.3-0.0.7), and, since 27.3-0.0.11, what the window system
did in every gap of 20 ms and more between two frames and how much the driver copied.

    pause_report.py FOLDER

Lays beside each other, on the clock that they share (uptime, microseconds):
SurfaceDrag-*.json, when each frame reached the panel; SurfaceNative-*-PID.log,
what WindowServer was doing (drivers/gpu/native/SurfaceWatch.h); and
surface-devices-*.log, the levels of the CPU (drivers/cpu/SurfaceCPU.cpp).
"""
import collections
import json
import re
import sys
from pathlib import Path

import report

SLOW = re.compile(r"SurfaceNative slow: at=(\d+) us=(\d+) op=(\S+)$")
PAUSE = re.compile(r"SurfaceNative pause: at=(\d+) us=(\d+) stacks=(\d+)$")
STACK = re.compile(r"SurfaceNative stack: ms=(\d+) thread=(\d+) running=([01]) calls=(.*)$")
COPIES = re.compile(r"SurfaceNative route: copies: at=(\d+) commits=(\d+) to-image (\d+), (\d+) KiB; to-buffer (\d+), (\d+) KiB; image-to-image (\d+), (\d+) KiB$")
# Where a thread waits. Its callers say for what.
WAITS = ("mach_msg", "semaphore_wait", "__psynch", "__ulock", "kevent", "__select", "poll", "__workq_kernreturn", "swtch", "usleep", "nanosleep")


def native(text):
    """The slow calls, and the pauses with their stacks: calls as (image, offset, symbol), the innermost first."""
    slow, pauses, left = [], [], 0
    for line in text.splitlines():
        if m := SLOW.search(line):
            slow.append(dict(at=int(m[1]), us=int(m[2]), op=m[3]))
        elif m := PAUSE.search(line):
            pauses.append(dict(at=int(m[1]), us=int(m[2]), stacks=[]))
            left = int(m[3])
        elif (m := STACK.search(line)) and left:
            left -= 1
            calls = [re.fullmatch(r"(.*?)\+([0-9a-f]+)\((.*)\)", c) for c in m[4].split(" | ")]
            pauses[-1]["stacks"].append(dict(ms=int(m[1]), thread=int(m[2]), running=m[3] == "1",
                                             calls=[(c[1], int(c[2], 16), c[3]) for c in calls if c]))
    return slow, pauses


def copies(text):
    """What the driver copied between two of its lines (27.3-0.0.11): per second, and the KiB into images for each commit."""
    rows = [tuple(map(int, m.groups())) for m in map(COPIES.search, text.splitlines()) if m]
    out = []
    for a, b in zip(rows, rows[1:]):
        seconds, commits = (b[0] - a[0]) / 1e6, b[1] - a[1]
        if seconds <= 0 or commits <= 0 or any(y < x for x, y in zip(a[2:], b[2:])):
            continue
        out.append(dict(at_s=round(b[0] / 1e6, 1), seconds=round(seconds, 1), commits=commits,
                        to_image=dict(copies=b[2] - a[2], mib=round((b[3] - a[3]) / 1024, 1), kib_a_commit=round((b[3] - a[3]) / commits, 1)),
                        to_buffer=dict(copies=b[4] - a[4], mib=round((b[5] - a[5]) / 1024, 1)),
                        image_to_image=dict(copies=b[6] - a[6], mib=round((b[7] - a[7]) / 1024, 1))))
    return out


def shapes(text):
    """Which copies those were (27.3-0.0.12): by direction, Mesa's number of the format and size, how often, the most texels first."""
    seen = collections.Counter()
    for line in text.splitlines():
        if m := re.search(r"SurfaceNative route: copied: at=\d+((?: [0-2]:\d+:\d+x\d+x\d+\*\d+)+)$", line):
            for one in m[1].split():
                shape, times = one.split("*")
                seen[shape] += int(times)
    def texels(shape):
        w, h, layers = map(int, shape.split(":")[2].split("x"))
        return w * h * layers
    way = ("buffer to image", "image to buffer", "image to image")
    return [dict(way=way[int(s[0])], format=int(s.split(":")[1]), size=s.split(":")[2], times=n, mpixels=round(n * texels(s) / 1e6, 1))
            for s, n in sorted(seen.items(), key=lambda x: -x[1] * texels(x[0]))]


def standing(pauses, most=8):
    """Of all pauses: how often a thread was seen running and in what, and how often the one that commits was seen waiting and
    for what (its callers). A pause in which it only waits for work is no stutter: nothing was there to draw."""
    busy, waiting = collections.Counter(), collections.Counter()
    for p in pauses:
        for s in p["stacks"]:
            outer = [c for c in s["calls"] if not any(w in c[2] for w in WAITS)][:3]
            (busy if s["running"] else waiting)[" < ".join(map(name, outer)) or "?"] += 1
    def top(seen):
        return [dict(seen=n, calls=calls) for calls, n in seen.most_common(most)]
    return dict(pauses=len(pauses), ms=round(sum(p["us"] for p in pauses) / 1000), running_samples=sum(busy.values()), waiting_samples=sum(waiting.values()),
                only_waiting=sum(bool(p["stacks"]) and not any(s["running"] for s in p["stacks"]) for p in pauses), running=top(busy), waiting=top(waiting))


def levels(text):
    """The clock of each cluster over time: [(milliseconds, MHz)]."""
    table, moves = {0: {}, 1: {}}, {0: [], 1: []}
    for line in text.splitlines():
        found = report.decode(line)
        if not found:
            continue
        tag, row = found
        if tag == "cpulevels":
            for i in range(8):
                if row[f"k{i}"]:
                    table[row["n"]][row["from"] + i] = row[f"k{i}"] // 1000
        elif tag == "cpumoves":
            for m in row["moves"]:
                moves[m["cluster"]].append((m["at_ms"], m["place"]))
    return {c: [(t, table[c].get(p, 0)) for t, p in sorted(set(moves[c]))] for c in moves}


def clock(history, ms, back=50):
    """The clock at MS and the lowest of the BACK milliseconds before; None before the first change."""
    before = [v for t, v in history if t <= ms]
    if not before:
        return None
    recent = [v for t, v in history if ms - back < t <= ms]
    first = [v for t, v in history if t <= ms - back]
    return before[-1], min(recent + first[-1:] or before[-1:])


def name(call):
    image, offset, symbol = call
    return f"{image}:{symbol or hex(offset)}"


def busiest(stacks, most=4):
    """What the threads were in: the innermost calls that are no wait, by how often they were seen."""
    seen = collections.Counter()
    for s in stacks:
        inner = [c for c in s["calls"] if not any(w in c[2] for w in WAITS)][:3]
        if s["running"] and inner:
            seen[" < ".join(map(name, inner))] += 1
    return [dict(seen=n, calls=calls) for calls, n in seen.most_common(most)]


def lay(drag, slow, pauses, cpu):
    start, end, period = drag["start"], drag["end"], 1e6 / drag["display_hz"]
    frames = [f for f in drag["frames"] if start <= f[1] <= f[2] <= end]
    out = []
    for a, b in zip(frames, frames[1:]):
        gap = b[2] - a[2]
        if gap <= 1.5 * period:
            continue
        near = [p for p in pauses if p["at"] < b[1] and p["at"] + p["us"] > a[1] - 2000]
        out.append(dict(at_s=round((a[2] - start) / 1e6, 2), gap_ms=round(gap / 1000, 1), handed_over_ms=round((b[1] - a[1]) / 1000, 1),
                        slow=[dict(op=s["op"], ms=round(s["us"] / 1000, 1)) for s in slow if s["at"] < b[1] and s["at"] + s["us"] > a[1] - 2000],
                        doing=busiest([s for p in near for s in p["stacks"]]),
                        cpu={c: clock(cpu[c], a[1] / 1000) for c in cpu}))
    return dict(frames=len(frames), late=len(out), late_by_windowserver=sum(o["handed_over_ms"] > 1.5 * period / 1000 for o in out), pauses=out)


def main(folder):
    folder = Path(folder)
    slow, pauses, cpu, copied = [], [], {0: [], 1: []}, {}
    for f in folder.glob("SurfaceNative-*-[0-9]*.log"):
        a, b = native(f.read_text(errors="replace"))
        slow += a
        pauses += b
        if found := copies(f.read_text(errors="replace")):
            copied[f.name] = dict(each_ten_seconds=found, shapes=shapes(f.read_text(errors="replace")))
    for f in folder.glob("surface-devices-*.log"):
        cpu = levels(f.read_text(errors="replace"))
    runs = {}
    for f in sorted(folder.glob("SurfaceDrag-*.json"), key=lambda f: json.loads(f.read_text())["start"]):
        runs[f.name] = lay(json.loads(f.read_text()), slow, pauses, cpu)
    json.dump(dict(slow_calls=collections.Counter(s["op"] for s in slow), pauses=len(pauses), runs=runs, standing=standing(pauses), copies=copied), sys.stdout, indent=1)
    print()


if __name__ == "__main__":
    main(sys.argv[1])
