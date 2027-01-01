# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "diagnostics"))
from ep0_report import Requests, report


PREP = "AppleUSBXHCIRequest::prepare: device 1 endpoint 0x00: "
BASE = PREP + "16-TRB chain at 0x123400"
SETUP = "0x0012000001000680 00400008 00030841"


def event(ptr, residual=0, control=0x01018001):
    return ("AppleUSBXHCIRequest::update: device 1 endpoint 0x00: transfer TRB " +
            f"{SETUP}, event TRB {ptr:#x} {0x04000000 | residual:08x} {control:08x}")


class NativeTrace(unittest.TestCase):
    def test_phase_requires_matched_pointer_not_byte_count(self):
        for i, name in enumerate(("SETUP", "DATA_IN", "STATUS")):
            state = Requests()
            state.feed(BASE, 1)
            state.feed(PREP + SETUP, 1)
            msg = event(0x123400 + 16 * i, 0)
            out = state.feed(msg, 2)
            self.assertEqual(out, dict(source="xHCI", device=1, slot=1, event=name,
                                       completion=4, residual=0))
            self.assertEqual(state.feed(msg)["event"], "unknown")

    def test_sessions_and_threads_do_not_share_incomplete_requests(self):
        messages = [(1, 1, "", BASE), (1, 2, "", PREP + SETUP), (1, 3, "", event(0x123400)),
                    (2, 1, "", BASE), (2, 1, "", PREP + SETUP), (3, 1, "", event(0x123420))]
        self.assertEqual([r["event"] for r in report(messages)], ["unknown", "unknown"])

    def test_ignore_other_transfers_and_only_label_the_root_port(self):
        state = Requests()
        for control in (0x01038001, 0x01018401, 0x01018005, 0x00018001):
            self.assertIsNone(state.feed(event(0x123410, 18, control)))
        state.feed(BASE)
        state.feed(PREP + SETUP.replace("0012", "0008"))
        self.assertEqual(state.feed(event(0x123410, 18))["event"], "unknown")
        msg = ("AppleUSBIORequest::complete: device 1 (SurfaceHubDevice@02100000) "
               "endpoint 0x00: status 0xe00002ed (transaction error): 0 bytes transferred")
        self.assertEqual(state.feed(msg), dict(source="URS1", device=1, status="0xe00002ed", transferred=0))
        self.assertIsNone(state.feed(msg.replace("@021", "@011")))
