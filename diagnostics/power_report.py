#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Why the Surface was reset: the power management chip's own record, and the runs of SurfacePower.app.

  power_report.py JOURNAL [JOURNAL...] [--runs LOG]

JOURNAL is a surface-devices-*.log (27.3-0.1.1 and later), whose "powerdata" lines are the chip's memory pages 0x70 to 0x7f as they were
at that start (platform/PowerLog.h). LOG is SurfacePower-*.log (power.m).

The record's format is Qualcomm's (pmic-pon-log.c in its kernels, read as a specification): in the pages 0x74 and 0x75 a ring of
entries of four bytes, the state of the power sequence, an event and two bytes that belong to it. It has no times, so the last
entries are those of the start that wrote the journal, and the ones before them of the starts and resets before.
"""
import argparse
import json
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import report  # noqa: E402

COUNT, PUSH, PUSH_PAGE, BEGIN, END = 0x45, 0x46, 0x47, 0x4b, 0xbf
SIZE = END - BEGIN + 1
STATES = ("fault", "power-on", "power-off", "on", "reset", "off", "fault", "warm-reset")
FAULT1 = ("general fault 0", "general fault 1", "general fault 2", "general fault 3", "reference fault", "voltage too high", "voltage too low", "reference voltage lost")
FAULT2 = (None, None, "reference voltage lost", "fault line pulled", "watchdog", "sequence refused", "restarted", "too hot")
FAULT3 = tuple(f"general fault {i}" for i in range(4, 12))
S3 = (None, None, None, None, "fault line pulled", "watchdog", "sequence refused", "power button held")
SUPPLY = (None, None, None, None, None, None, "supply gone", "digital supply gone")
RESET_TYPES = {1: "warm reset", 4: "shutdown", 7: "hard reset"}
# By their number: chip, block and interrupt. The first are the main chip's own.
TRIGGERS = {0x80: "power button held", 0x81: "reset button held", 0x82: "both buttons held", 0x83: "the chip's watchdog",
            0x84: "the processor let go (PS_HOLD)", 0x85: "software", 0x86: "reset button", 0x87: "power button",
            0x0621: "alarm clock", 0x0640: "a short loss of power"}


def names(bits, table):
    return [table[i] or f"bit {i}" for i in range(8) if bits >> i & 1]


def trigger(code):
    if code in TRIGGERS:
        return TRIGGERS[code]
    chip, block, line = code >> 12, code >> 4 & 0xff, code & 7
    # Every regulator chip has its overcurrent alarm in block 0x1d, and the battery's current limit in 0x1e and 0x1f (chips 2 and 3 there).
    what = "too much current" if block == 0x1d else "battery current limit" if block in (0x1e, 0x1f) else "block %#x line %d" % (block, line)
    return "chip %d: %s" % (chip, what)


def entry(state, event, high, low):
    """One entry in words. SERIOUS: something that is not part of a start or a wanted reset."""
    data, serious = high << 8 | low, False
    if event == 0x01:
        text = "started by: " + trigger(data)
    elif event == 0x06:
        text = "reset by: " + trigger(data)
        serious = "current" in text or "watchdog" in text
    elif event == 0x07:
        text = "kind: " + RESET_TYPES.get(low, str(low))
    elif event == 0x08:
        text = f"warm resets so far: {low}"
    elif event == 0x09 or 0x10 <= event <= 0x1c:
        found = names(low, FAULT1) + names(high, FAULT2)
        where = "main chip" if event == 0x09 else f"chip {event - 0x0f}"
        text, serious = f"{where}: " + (", ".join(found) or "no fault"), bool(found)
    elif event == 0x0a:
        found = names(low, FAULT3)
        text, serious = "main chip: " + (", ".join(found) or "no fault"), bool(found)
    elif event == 0x0b:
        text = f"sequence at {data:#06x} when it failed"
    elif event == 0x0c:
        found = names(high, SUPPLY) + names(low, S3)
        text, serious = "deepest reset: " + (", ".join(found) or "no reason"), bool(found)
    elif event == 0x20:
        text, serious = "rails: " + ("a fault" if data else "no fault"), bool(data)
    else:
        text = {0x02: "settings copied", 0x03: "trimmed", 0x04: "voltages checked", 0x05: "chips found: %#06x" % data, 0x0d: "power sequence begins",
                0x0e: "power is on", 0x0f: "waits for the processor"}.get(event, "event %#x, %#06x" % (event, data))
    return dict(state=STATES[state] if state < 8 else state, event=event, data=data, text=text, serious=serious)


def ring(pages):
    """The entries in order, the oldest first, from {page: 256 bytes}; None where these pages are no such record."""
    head = pages.get(0x74)
    if head is None:
        return None
    count, push, at = head[COUNT] + 1, head[PUSH], head[PUSH_PAGE]
    if count > 8 or not BEGIN <= push <= END or at >= count or any(0x74 + i not in pages for i in range(count)):
        return None
    data = b"".join(pages[0x74 + i][BEGIN:END + 1] for i in range(count))
    end = at * SIZE + push - BEGIN
    start = end - len(data) // 4 * 4
    found = []
    for i in range(len(data) // 4):
        four = [data[(start + 4 * i + k) % len(data)] for k in range(4)]
        if any(four):
            found.append(entry(*four))
    return found


def journal(text):
    pages, bus = {}, None
    for line in text.splitlines():
        if " power" not in line:
            continue
        row = report.decode(line)
        if row and row[0] == "powerbus":
            bus = row[1]
        elif row and row[0] == "powerdata":
            words = b"".join(row[1][f"w{i}"].to_bytes(4, "little") for i in range(8))
            pages.setdefault(row[1]["page"], bytearray(256))[row[1]["at"]:row[1]["at"] + 32] = words
    entries = ring(pages)
    found = dict(bus=bus, pages=[f"{p:#x}" for p in sorted(pages)], record=entries is not None)
    if entries is None:
        # For a look by hand: the chip may keep the record elsewhere.
        found["raw"] = {f"{p:#x}": bytes(b).hex() for p, b in sorted(pages.items()) if any(b)}
        return found
    # Cut into starts: each ends with "power is on".
    starts, now = [], []
    for e in entries:
        now.append(e)
        if e["event"] == 0x0e:
            starts.append(now)
            now = []
    if now:
        starts.append(now)
    found["starts"] = [dict(entries=[f"{e['state']}: {e['text']}" for e in s], serious=[e["text"] for e in s if e["serious"]]) for s in starts]
    return found


def runs(text):
    """SurfacePower's log: what each surrounding came to."""
    found, open_run = {}, None

    def lost():
        if open_run:
            found.setdefault(open_run["group"], dict(done=0, resets=0, runs=[]))["resets"] += 1
            found[open_run["group"]]["runs"].append(dict(open_run, reset=True))
    for line in text.splitlines():
        words = line.split(" ")
        if words[0] not in ("begin", "end", "stopped"):
            continue
        if words[0] == "stopped":
            open_run = None
            continue
        row = dict(w.split("=", 1) for w in words[1:])
        if not re.fullmatch(r"low|cpu|disk|full", row.get("group", "")):
            raise ValueError("a run of no known kind: " + line[:80])
        if words[0] == "begin":
            lost()
            open_run = row
        elif open_run and open_run["n"] == row["n"]:
            group = found.setdefault(row["group"], dict(done=0, resets=0, runs=[]))
            group["done"] += 1
            group["runs"].append(dict(row, battery_before=open_run["battery"], disks_before=open_run["disks"]))
            open_run = None
    lost()
    return found


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("journal", type=Path, nargs="+")
    parser.add_argument("--runs", type=Path)
    arguments = parser.parse_args()
    result = {p.name: journal(p.read_bytes().replace(b"\0", b"").decode("utf-8", "replace")) for p in arguments.journal}
    if arguments.runs:
        result["runs"] = runs(arguments.runs.read_text())
    print(json.dumps(result, indent=1, ensure_ascii=False))
