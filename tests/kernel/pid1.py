#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Stage only signed arm64e slices and the matching Apple OS trust cache locally."""
import hashlib
from pathlib import Path
import plistlib
import re
import struct
import subprocess as sp
import tempfile

WORK = Path(__file__).resolve().parents[2] / "build/surface-m2/kc-test"
DISK = WORK / "pid1.img"
TRUST = WORK / "pid1.trustcache"
# Public file digests, not device identifiers. Pin the version tested on the host.
PINS = {
    "launchd": "b0327a2e1fff83ada0d2963a935d8bcfa8ab09c841fb7e1a0e8d10d4ba68fd07",
    "dyld": "fe9d8b96899e89b59e062337d8a550e8f94a61c6f1fa4adcc03078203d31c1c3",
}
CACHE = "5b2c9a60d3f6bbe986dd186d01eea7b8c11b5af8776d70a5ac65fb38b51725d2"


def disk(launchd, dyld):
    if not launchd or len(dyld) < 4100:
        raise ValueError("incomplete signed files")
    offset = 4096 + ((len(launchd) + 4095) & ~4095)
    size = offset + ((len(dyld) + 4095) & ~4095)
    if size > 32 << 20:
        raise ValueError("mockfs image too large")
    image = bytearray(size)
    struct.pack_into("<8sII4Q", image, 0, b"N4KROOT", 1, 2, 4096, len(launchd), offset, len(dyld))
    image[4096:4096+len(launchd)] = launchd
    image[offset:offset+len(dyld)] = dyld
    return bytes(image)


def verify_slice(source, folder, ident):
    dest = folder / source.name
    sp.run(["lipo", "-thin", "arm64e", source, "-output", dest], check=True)
    blob = dest.read_bytes()
    if hashlib.sha256(blob).hexdigest() != PINS[source.name]:
        raise ValueError(f"need the 26B131 {source.name} arm64e slice")
    sp.run(["codesign", "--verify", "--strict", f'-R=anchor apple and identifier "{ident}"', dest], check=True)
    meta = sp.check_output(["codesign", "-dvvv", dest], stderr=sp.STDOUT)
    cdhash = re.search(rb"^CDHash=([a-f0-9]{40})$", meta, re.M)
    if not cdhash:
        raise ValueError("missing code directory hash")
    return blob, bytes.fromhex(cdhash[1].decode())


def bundle(payload, hashes):
    # The IM4P header length and type below are for this one pinned, unencrypted member.
    if hashlib.sha256(payload).hexdigest() != CACHE or payload[7:11] != b"IM4P" or payload[13:17] != b"trst":
        raise ValueError("expected the original 26B131 StaticTrustCache")
    module = payload[25:]
    count, = struct.unpack_from("<I", module, 20)
    if len(module) != 24 + count * 24 or module[:4] != struct.pack("<I", 2):
        raise ValueError("invalid OS module")
    entries = {module[i:i+20] for i in range(24, len(module), 24)}
    if not hashes.issubset(entries):
        raise ValueError("signed code absent from the OS trust cache")
    return struct.pack("<II", 1, 8) + module


def get_os_cache(hashes):
    for path in Path("/System/Volumes/Preboot").glob("*/restore/Firmware/*.trustcache"):
        raw = path.read_bytes()
        if hashlib.sha256(raw).hexdigest() != CACHE:
            continue
        manifest = plistlib.loads((path.parents[1] / "BuildManifest.plist").read_bytes())
        if manifest["ProductBuildVersion"] != "26B131":
            continue
        for item in manifest["BuildIdentities"]:
            ref = item["Manifest"].get("StaticTrustCache", {})
            if ref.get("Digest") == hashlib.sha384(raw).digest():
                return bundle(raw, hashes)
    raise ValueError("no matching macOS 26B131 StaticTrustCache on this Mac")


def inputs():
    image, tc = DISK.read_bytes(), TRUST.read_bytes()
    if (hashlib.sha256(image).hexdigest() != "071c3472aa6e61fb0e01531b40c44f643719db87de581630597b020e95f5ef4f" or
            hashlib.sha256(tc).hexdigest() != "4ab69e6de8c923b01e949dcf0bc7568d970cce41971c479d10353cf402cffeef"):
        raise ValueError("expected the verified platform test pair")
    offset, size = struct.unpack_from("<QQ", image, 32)
    return image, tc, image[offset:offset+size]


def header(name, contents):
    # Keep the local EFI test limited to the two exact files and unchanged module.
    lines = [f"STATIC CONST UINT8 {name}[] ="]
    for i in range(0, len(contents), 256):
        lines.append('  "' + "".join(f"\\x{b:02x}" for b in contents[i:i+256]) + '"')
    return "\n".join(lines) + ";\n"


def main():
    WORK.mkdir(mode=0o700, parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=WORK) as tmp:
        init, h1 = verify_slice(Path("/sbin/launchd"), Path(tmp), "com.apple.xpc.launchd")
        dyld, h2 = verify_slice(Path("/usr/lib/dyld"), Path(tmp), "com.apple.darwin.ignition")
        tc = get_os_cache({h1, h2})
        image = disk(init, dyld)
        (WORK / "SurfacePid1.h").write_text(header("SurfacePid1Disk", image) + header("SurfacePid1Trust", tc))
        DISK.write_bytes(image)
        TRUST.write_bytes(tc)
        print("Verified both Apple signatures, manifest and static cache membership")
        print(hashlib.sha256(image).hexdigest(), hashlib.sha256(tc).hexdigest())


if __name__ == "__main__":
    main()
