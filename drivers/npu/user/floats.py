#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""floats.py < disassembly: whether a module for the NPU puts a value of the vector units' inner format (qf16, qf32) into memory as it is, which V81
does not bring back right (floats.h). Follows every way through each function, says the places that do, and fails."""
import re
import sys

SET = re.compile(r"(?<![\w(+#])v(\d+)(?::(\d+))?(?:\.(\w+))? [-+|&^]?= ")
STORE = re.compile(r"vmemu?\([^)]*\)(?::nt)? = v(\d+)")


def functions(lines):
    """Each function's name and packets: address, what the packet's instructions are, where else it may go on, whether also behind itself."""
    name, packets, now, at = None, [], [], None
    for line in [*lines, "0 <end>:"]:
        if m := re.match(r"[0-9a-f]+ <(.*)>:", line):
            if name:
                begins = {(level, int(to, 16)) for _, text, _, _ in packets for level, to in re.findall(r"loop([01])\(0x([0-9a-f]+)", text)}
                for here, text, to, _ in packets:
                    for level in re.findall(r"endloop([01])", text):        # to the nearest beginning, in front if there is one
                        to.add(min((t for k, t in begins if k == level), key=lambda t: (t > here, abs(t - here))))
                yield name, packets
            name, packets, now, at = m[1], [], [], None
        elif (m := re.match(r"\s*([0-9a-f]+): ?(.*)", line)) and name:
            at = int(m[1], 16) if at is None else at
            now.append(m[2])
            if "}" in m[2]:
                text = "\n".join(now)
                ends = re.search(r"(?:^|[{\n;]\s*)(?:jump 0x|jumpr r31|dealloc_return)", text)
                packets.append((at, text, {int(x, 16) for x in re.findall(r"jump(?::\w+)? 0x([0-9a-f]+)", text)}, not ends))
                now, at = [], None


def kept(lines):
    """The places that do: the function, the address and the instruction."""
    found = []
    for name, packets in functions(lines):
        index = {p[0]: i for i, p in enumerate(packets)}
        inner, todo, bad = {0: frozenset()}, [0], {}
        while todo:
            i = todo.pop()
            if i >= len(packets):
                continue
            at, text, to, on = packets[i]
            now = set(inner[i])
            before = frozenset(now)
            for high, low, kind in SET.findall(text):
                for v in filter(None, (high, low)):
                    (now.add if kind in ("qf16", "qf32") else now.discard)(v)
            for m in STORE.finditer(text):
                if m[1] in (now if text[m.end():m.end() + 4] == ".new" or f"v{m[1]}.cur = " in text else before):
                    bad[at] = m[0]
            if re.search(r"\bcallr? ", text):       # no register of this kind outlives a call, and what comes back is a float
                now = set()
            for j in [index[t] for t in to if t in index] + ([i + 1] if on else []):
                if j not in inner or not now <= inner[j]:
                    inner[j] = inner.get(j, frozenset()) | now
                    todo.append(j)
        found += [(name, at, what) for at, what in sorted(bad.items())]
    return found


if __name__ == "__main__":
    text = sys.stdin.read().splitlines()
    if not any("qf32" in line for line in text):
        sys.exit("floats.py: not the disassembly of such a module")
    if bad := kept(text):
        sys.exit("the inner format goes through memory:\n" + "\n".join(f"  {n} at {a:#x}: {w}" for n, a, w in bad))
