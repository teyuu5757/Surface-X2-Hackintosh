#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Decode the plug-in's "sites" lines: where render passes were first refused.

The plug-in logs, at most every five seconds, every source line at which a
pass left the GPU path, with a count. Input is text that contains those lines,
for example the output of `log show`. With --source, each site is printed with
its line of the plug-in source that the build was made from.
"""
import argparse
import re
import sys
from pathlib import Path

LINE = re.compile(r"SurfaceMetal (rc[0-9]+) sites seq=([0-9]+) part=([0-9]+) events=([0-9]+) lost=([0-9]+)((?: [0-6][ -~]{2}[0-9]+=[0-9]+)+)")
ITEM = re.compile(r" ([0-6])([ -~]{2})([0-9]+)=([0-9]+)")
CALLS = re.compile(r"SurfaceMetal (rc[0-9]+) calls seq=([0-9]+) lost=([0-9]+)((?: [A-Za-z_:][A-Za-z0-9_:]*=[0-9]+\+[0-9]+)+)")
CALL = re.compile(r" ([A-Za-z_:][A-Za-z0-9_:]*)=([0-9]+)\+([0-9]+)")
STATES = ("first refusal of a command", "refused after a replayed pass", "not tried", "accepted", "whole commands",
          "kept in the queue for the original encoder", "original encoder opened during encoding")
PSEUDO = {
    ("ok", 0): "accepted, everything before on the GPU", ("ok", 1): "accepted after a replayed pass",
    ("ok", 2): "accepted: a pass without recorded draws",
    ("nt", 1): "not tried: the command was not draining", ("nt", 2): "not tried: an earlier pass cut the history",
    ("nt", 3): "not tried: its pipeline cannot run here",
    ("no", 4): "no recorded draws, after a replayed pass", ("no", 5): "no recorded draws, encoder not ended",
    ("no", 6): "no recorded draws, not a simple pass", ("no", 7): "no recorded draws, simple pass failed",
    ("??", 0): "refused without a recorded site",
    # State 5: the pass stays queued and is replayed at commit.
    ("st", 1): "cull mode other than none", ("st", 2): "fill mode other than fill", ("st", 3): "unknown winding",
    ("ds", 0): "depth or stencil state that is not passive", ("sa", 0): "store action of attachment 0",
    ("sa", 1): "store action of another attachment", ("bi", 0): "buffer index 31 or above",
    ("by", 1): "inline bytes above 4096 or index 31", ("fw", 1): "a selector the recorder does not know (see calls)",
    ("ea", 1): "attachments: no target", ("ea", 2): "attachments: size", ("ea", 3): "attachments: format",
    ("ea", 4): "attachments: layout", ("ea", 5): "attachments: resolve", ("ea", 6): "attachments: store action",
    ("ea", 7): "attachments: load action", ("ea", 8): "attachments: visibility", ("ea", 9): "attachments: render area",
    ("ea", 10): "attachments: tiling", ("ea", 11): "attachments: depth or stencil", ("ea", 12): "attachments: extra color",
    ("ea", 13): "attachments: aliased color", ("ea", 14): "attachments: sample positions",
    # State 6: the command is mixed from here on.
    ("be", 0): "command turned mixed while encoding: blit", ("be", 1): "command turned mixed while encoding: compute",
    ("be", 2): "command turned mixed while encoding: render pass", ("be", 3): "command turned mixed while encoding: event",
    ("bd", 0): "command turned mixed at commit: blit", ("bd", 1): "command turned mixed at commit: compute",
    ("bd", 2): "command turned mixed at commit: replayed pass", ("bd", 3): "command turned mixed at commit: event",
    ("en", 1): "pass created with the original encoder: queue full",
    ("en", 2): "pass created with the original encoder: mixed command, target must be loaded",
    ("en", 3): "pass created with the original encoder: no command",
    ("fw", 0): "a selector with a pointer argument (see calls)", ("rc", 2): "call after the probe pipeline",
    ("rc", 3): "call after the end of encoding", ("rc", 4): "more than 4096 calls in one pass",
    ("rg", 0): "buffer range out of bounds", ("rg", 1): "texture range out of bounds", ("rg", 2): "sampler range out of bounds",
    ("by", 0): "inline bytes: no data or above 1 MiB", ("pi", 1): "probe pipeline on a used encoder",
    ("dr", 0): "draw before any state", ("dr", 1): "draw of the probe pipeline that is not its triangle",
}


def latest(text, process=None):
    """The complete report with the highest sequence number, per release."""
    reports = {}
    for row in text.splitlines():
        if process and process not in row:
            continue
        m = LINE.search(row)
        if not m:
            continue
        release, seq, part, events, lost = m[1], int(m[2]), int(m[3]), int(m[4]), int(m[5])
        items = [(int(s), name, int(line), int(n)) for s, name, line, n in ITEM.findall(m[6])]
        entry = reports.setdefault((release, seq), dict(events=events, lost=lost, parts={}))
        if part in entry["parts"] or (entry["events"], entry["lost"]) != (events, lost):
            raise ValueError("two processes in one input: pass a process name")
        entry["parts"][part] = items
    best = {}
    for (release, seq), entry in reports.items():
        if sorted(entry["parts"]) != list(range(len(entry["parts"]))):
            continue  # a part is missing
        if release not in best or seq > best[release][0]:
            best[release] = (seq, entry)
    out = {}
    for release, (seq, entry) in best.items():
        rows = [item for part in sorted(entry["parts"]) for item in entry["parts"][part]]
        if len({r[:3] for r in rows}) != len(rows):
            raise ValueError("a site is listed twice")
        out[release] = dict(seq=seq, events=entry["events"], lost=entry["lost"], rows=rows, calls=[])
    # Selectors passed on to the original encoder, from the same report.
    for row in text.splitlines():
        if process and process not in row:
            continue
        m = CALLS.search(row)
        if m and m[1] in out and int(m[2]) == out[m[1]]["seq"]:
            out[m[1]]["calls"] = [(name, int(w), int(o)) for name, w, o in CALL.findall(m[4])]
            out[m[1]]["calls_lost"] = int(m[3])
    return out


def describe(name, line, source):
    if (name, line) in PSEUDO:
        return PSEUDO[name, line]
    if name in ("np", "ix", "al"):
        return {"np": "commands with %d passes or uploads", "ix": "first replayed pass at position %d",
                "al": "commands that ran on the GPU in full%.0s"}[name] % line
    if source:
        files = sorted(f for f in Path(source).glob("*") if f.is_file() and
                       (f.name[7:9] if f.name.startswith("Surface") else f.name[:2]) == name)
        if len(files) == 1:
            rows = files[0].read_text(errors="replace").splitlines()
            if 0 < line <= len(rows):
                text = rows[line-1].strip()
                # A bare return says little: add the condition above it.
                if len(text) < 40 and line > 1:
                    text = rows[line-2].strip() + " " + text
                return "%s:%d  %s" % (files[0].name, line, text[:150])
    return "%s line %d" % (name, line)


def render(report, source=None):
    out = ["sequence %d, %d events, %d not counted" % (report["seq"], report["events"], report["lost"])]
    for state, title in enumerate(STATES):
        rows = sorted((r for r in report["rows"] if r[0] == state), key=lambda r: (-r[3], r[1], r[2]))
        if not rows:
            continue
        total = sum(r[3] for r in rows)
        out.append("%s: %d" % (title, total))
        for _, name, line, n in rows:
            out.append("  %6d  %5.1f%%  %s" % (n, 100*n/total, describe(name, line, source)))
    if report.get("calls"):
        out.append("selectors passed on (kept in the queue + opened the original encoder), %d not counted" % report.get("calls_lost", 0))
        for name, waited, opened in sorted(report["calls"], key=lambda r: (-(r[1]+r[2]), r[0])):
            out.append("  %6d + %-6d %s" % (waited, opened, name))
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("log", help="text with the plug-in's log lines, - for standard input")
    ap.add_argument("--source", help="folder with the plug-in sources of that build")
    ap.add_argument("--process", help="only lines that contain this text, e.g. WindowServer")
    args = ap.parse_args()
    text = sys.stdin.read() if args.log == "-" else Path(args.log).read_text(errors="replace")
    reports = latest(text, args.process)
    if not reports:
        print("no sites report found")
        return 1
    for release, report in sorted(reports.items()):
        print("==", release)
        print(render(report, args.source))
    return 0


if __name__ == "__main__":
    sys.exit(main())
