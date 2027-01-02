# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.7.11. The table of security hooks (struct mac_policy_ops) of our kernel against those of Apple's extensions in the collection. Each entry is a
signed pointer, and the signature says what type its function has: one that does not fit ends the kernel when the hook is called for the first time, as
EndpointSecurity's did in 27.3-0.7.2. The published source of a kernel may differ from the one that Apple has built."""
from pathlib import Path
import re
import struct
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
WORK = ROOT / "build/surface-m5/26C60"
KERNEL, COLLECTION = WORK / "kernel-surface-m5.macho", WORK / "storage-urs1-sam/m5.kc"


def calls(kernel):
    """Where in the table the kernel's functions take a hook from, and the signature that they expect."""
    names = [line.split() for line in subprocess.check_output(["nm", kernel], text=True).splitlines() if re.search(r" _{1,3}mac_\w+$", line)]
    places = sorted(int(n[0], 16) for n in names)
    code = subprocess.check_output(["xcrun", "llvm-objdump", "-d", "--no-show-raw-insn", f"--start-address={places[0]:#x}", f"--stop-address={places[-1] + 0x1000:#x}", kernel],
                                   text=True, stderr=subprocess.DEVNULL)
    found, inside, loads, numbers = {}, False, {}, {}
    for line in code.splitlines():
        if m := re.match(r"^[0-9a-f]+ <(\S+)>:", line):
            inside, loads, numbers = "mac_" in m[1], {}, {}
        elif not inside:
            continue
        elif m := re.search(r"ldr\s+(x\d+), \[x\d+, #(0x[0-9a-f]+)\]", line):
            loads[m[1]] = int(m[2], 16)
        elif m := re.search(r"mov\s+(x\d+), #(0x[0-9a-f]+)", line):
            numbers[m[1]] = int(m[2], 16)
        elif (m := re.search(r"mov\s+(x\d+), (x\d+)$", line.strip())) and m[2] in loads:
            loads[m[1]] = loads[m[2]]
        elif (m := re.search(r"blraa\s+(x\d+), (x\d+)", line)) and m[1] in loads and m[2] in numbers:
            found.setdefault(loads[m[1]], set()).add(numbers[m[2]])
    return found


def pointers(collection, wanted):
    """The signed function pointers in the data of an extension (DYLD_CHAINED_PTR_64_KERNEL_CACHE): where, and the signature."""
    data, found = collection, {}
    at = 32
    for _ in range(struct.unpack_from("<I", data, 16)[0]):
        command, size = struct.unpack_from("<II", data, at)
        if command == 0x80000035:
            _, start, name = struct.unpack_from("<QQI", data, at + 8)
            if data[at + name:at + size].split(b"\0")[0].decode() == wanted:
                place = start + 32
                for _ in range(struct.unpack_from("<I", data, start + 16)[0]):
                    kind, length = struct.unpack_from("<II", data, place)
                    if kind == 0x19 and data[place + 8:place + 24].startswith((b"__DATA", b"__AUTH")):
                        address, _, first, many = struct.unpack_from("<QQQQ", data, place + 24)
                        for i in range(first, first + many - 7, 8):
                            word, = struct.unpack_from("<Q", data, i)
                            if word >> 63 and not word >> 48 & 7:       # signed, by the key for functions, its own place not in the signature
                                found[address + i - first] = word >> 32 & 0xffff
                    place += length
        at += size
    return found


def words(collection, wanted):
    """The machine code of an extension, word by word."""
    at = 32
    for _ in range(struct.unpack_from("<I", collection, 16)[0]):
        command, size = struct.unpack_from("<II", collection, at)
        if command == 0x80000035:
            _, start, name = struct.unpack_from("<QQI", collection, at + 8)
            if collection[at + name:at + size].split(b"\0")[0].decode() == wanted:
                place = start + 32
                for _ in range(struct.unpack_from("<I", collection, start + 16)[0]):
                    kind, length = struct.unpack_from("<II", collection, place)
                    if kind == 0x19 and collection[place + 8:place + 24].startswith(b"__TEXT_EXEC"):
                        _, _, first, many = struct.unpack_from("<QQQQ", collection, place + 24)
                        return struct.unpack_from(f"<{many // 4}I", collection, first)
                    place += length
        at += size
    return ()


@unittest.skipUnless(KERNEL.is_file() and COLLECTION.is_file(), "needs the linked kernel and its collection")
class Hooks(unittest.TestCase):
    def test_types(self):
        want = calls(KERNEL)
        self.assertGreater(len(want), 250)
        data = COLLECTION.read_bytes()
        for name, least in (("com.apple.iokit.EndpointSecurity", 80), ("com.apple.security.sandbox", 150), ("com.apple.security.quarantine", 30)):
            have = pointers(data, name)
            self.assertTrue(have, name + " is not in the collection")
            # The table is where most of them fit.
            fits = lambda base: sum(have.get(base + at) in types for at, types in want.items())
            base = max({place - at for place in have for at in want}, key=fits)
            wrong = [hex(at) for at, types in want.items() if base + at in have and have[base + at] not in types]
            self.assertEqual(wrong, [], name)
            self.assertGreaterEqual(fits(base), least, name)
            print(f"{name}: {fits(base)} hooks, all of the type that the kernel calls")


if __name__ == "__main__":
    unittest.main()
