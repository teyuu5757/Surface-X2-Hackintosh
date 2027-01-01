# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""One test at a time has disk images attached. The installer looks at every disk that is there, as on the Surface, and stops when it finds two
of a kind: with another test's container next to its own it did (2026-12-30)."""
import fcntl
from pathlib import Path
import tempfile


def alone(case):
    """Until CASE is over, its other clean-ups included: call this before the first image."""
    file = open(Path(tempfile.gettempdir()) / "surface-test-images.lock", "w")
    case.addCleanup(file.close)
    fcntl.flock(file, fcntl.LOCK_EX)
