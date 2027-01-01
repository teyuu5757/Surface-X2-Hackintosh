#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Reduce native 26C60 USB traces without exporting addresses or input reports."""
import argparse
import json
from pathlib import Path
import re
import subprocess as sp


PREPARE = re.compile(r"AppleUSBXHCIRequest::prepare: device (\d+) endpoint 0x00: (.+)")
START = re.compile(r"16-TRB chain at (0x[0-9a-f]+)\b")
SETUP = r"0x0012000001000680 00400008 0003084[01]"
UPDATE = re.compile(r"AppleUSBXHCIRequest::update: device (\d+) endpoint 0x00: transfer TRB " +
                    SETUP + r", event TRB (0x[0-9a-f]+) ([0-9a-f]{8}) ([0-9a-f]{8})\b")
COMPLETE = re.compile(r"AppleUSBIORequest::complete: device (\d+) \(SurfaceHubDevice@02100000\) "
                      r"endpoint 0x00: status (0x[0-9a-f]+) \([^)]+\): (\d+) bytes transferred")
PHASES = ("SETUP", "DATA_IN", "STATUS")


class Requests:
    """One boot only. Device numbers may be reused by the two controllers."""

    def __init__(self):
        self.pending = {}
        self.chains = set()

    def feed(self, message, thread=0):
        match = COMPLETE.search(message)
        if match:
            device, status, count = match.groups()
            return dict(source="URS1", device=int(device), status=status, transferred=int(count))
        match = PREPARE.search(message)
        if match:
            device, data = match.groups()
            key = (thread, device)
            start = START.match(data)
            if start:
                base = int(start[1], 16)
                self.pending.pop(key, None)
                self.chains.discard((device, base))
                if base and not base % 16:
                    self.pending[key] = base
            elif key in self.pending:
                base = self.pending.pop(key)
                if re.fullmatch(SETUP, data.strip()):
                    self.chains.add((device, base))
            return None
        match = UPDATE.search(message)
        if not match:
            return None
        device = match[1]
        ptr, status, control = (int(value, 16) for value in match.groups()[1:])
        if (control >> 10 & 63 != 32 or control >> 16 & 31 != 1 or
                not control >> 24 or control & 4 or not status >> 24):
            return None
        # Native update() prints the SETUP TRB even on DATA/STATUS errors.
        # The event pointer supplies the actual offset in this measured TD.
        hits = [(i, (device, ptr - i * 16)) for i in range(3)
                if (device, ptr - i * 16) in self.chains]
        for _, key in hits:
            self.chains.remove(key)
        phase = PHASES[hits[0][0]] if len(hits) == 1 else "unknown"
        return dict(source="xHCI", device=int(device), slot=control >> 24, event=phase,
                    completion=status >> 24, residual=status & 0xffffff)


def events(directory):
    predicate = ('(senderImagePath ENDSWITH "AppleUSBXHCI" AND eventMessage CONTAINS "endpoint 0x00:") OR '
                 '(senderImagePath ENDSWITH "IOUSBHostFamily" AND eventMessage CONTAINS "SurfaceHubDevice@02100000")')
    cmd = ["/usr/bin/log", "show", "--directory", str(directory), "--style", "ndjson",
           "--info", "--debug", "--no-pager", "--predicate", predicate]
    with sp.Popen(cmd, stdout=sp.PIPE) as child:
        for line in child.stdout:
            if not line.startswith(b"{") or b'"bootUUID"' not in line:
                continue
            row = json.loads(line)
            yield row["bootUUID"], row["threadID"], row["timestamp"][11:26], row.get("eventMessage") or ""
        if child.wait():
            raise RuntimeError("cannot read guest diagnostics")


def report(rows):
    sessions = {}
    for boot, thread, stamp, message in rows:
        if boot not in sessions:
            sessions[boot] = (len(sessions) + 1, Requests())
        number, state = sessions[boot]
        item = state.feed(message, thread)
        if item:
            yield dict(boot=number, time=stamp, **item)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="private/var/db/diagnostics on read-only guest Data")
    options = parser.parse_args()
    for row in report(events(options.directory)):
        print(json.dumps(row))
