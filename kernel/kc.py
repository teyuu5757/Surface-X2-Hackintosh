#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Local fileset for Surface M2 (QEMU) or M3/M4 diagnostics. Use the pinned macOS VM providers."""
import argparse
import hashlib
import json
import os
import struct
from pathlib import Path
import subprocess as sp
import sys
import tempfile
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build/surface-m2"
WORK = BUILD / "kc-test"
DVM = ROOT / "refs/Droid-VM_macOS-DroidVM"
REV = "68afa90f8a39b41d1dfbfc30572a0a3b71986007"
PIN = "01332067965f721b7e6984348510b717ff346d253d7639212dcd9f6c6161afaf"
MEMBER = "1f686b08df055e0685c53a91712e34697edc43d3043b22ef15e34f1852d29b8fa7737ba3b36155078fddb575bd28ceec"
PROFILE = "configs/macos-27.2-26B123.json"
KERNEL = BUILD / "kernel-surface-kc.macho"
COLLECTION = WORK / "surface.kc"
M3_BUILD = ROOT / "build/surface-m3"
M3_KERNEL = M3_BUILD / "kernel-surface-m3.macho"
M3_COLLECTION = M3_BUILD / "kc/surface.kc"
M4_BUILD = ROOT / "build/surface-m4"
M4_KERNEL = M4_BUILD / "kernel-surface-m4.macho"
M4_COLLECTION = M4_BUILD / "kc/surface.kc"
AMFI = "com.apple.driver.AppleMobileFileIntegrity"
ROOTS = [AMFI, "com.apple.kec.pthread", "com.apple.iokit.IOStorageFamily",
         "com.apple.security.sandbox", "com.apple.security.quarantine",
         "com.apple.AppleSystemPolicy", "com.apple.iokit.EndpointSecurity"]
MEMBERS = {*ROOTS, "com.apple.kec.corecrypto", "com.apple.kext.CoreTrust",
           "com.apple.security.AppleImage4", "com.apple.security.Image4",
           "com.apple.iokit.CoreAnalyticsFamily", "com.apple.iokit.IOCryptoAcceleratorFamily",
           "com.apple.kext.AppleMatch", "com.apple.kernel"}
sys.path.insert(0, str(ROOT / "kernel"))
from verify_stage1 import check_surface_kernel


def pinned(tmp, *files):
    # Only run scripts from the locked object. Ignore working-tree overrides.
    for file in files:
        dest = tmp / file
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(sp.check_output(["git", "-C", DVM, "show", f"{REV}:{file}"]))


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def fetch(tmp, target):
    """Only the unencrypted vma2 kernelcache and manifest, via HTTP ranges."""
    pinned(tmp, PROFILE, "scripts/macos-inputs.py", "scripts/macos-fetch-member.py")
    sp.run([sys.executable, "-I", "scripts/macos-inputs.py", "--profile", PROFILE,
            "--output", "index"], check=True, cwd=tmp)
    sp.run([sys.executable, "-I", "scripts/macos-fetch-member.py", "KernelCache",
            "--profile", PROFILE, "--inventory", "index/identities.json",
            "--identity", "vma2macosap", "--output-dir", "raw", "--jobs", "2"], check=True, cwd=tmp)
    data = (tmp / "raw/kernelcache.release.vma2").read_bytes()
    if hashlib.sha384(data).hexdigest() != MEMBER:
        raise ValueError("unexpected macOS VM kernelcache")
    start = data.index(b"bvx2")
    size = int.from_bytes(data[start-4:start], "big")
    if data[start-6:start-4] != b"\x04\x84" or data[start+size-4:start+size] != b"bvx$":
        raise ValueError("expected a compressed kernelcache payload")
    output = tmp / "kc27.bin"
    sp.run(["/usr/bin/compression_tool", "-decode", "-a", "lzfse", "-o", output],
           input=data[start:start+size], check=True)
    if digest(output) != PIN:
        raise ValueError("unexpected decompressed collection")
    output.replace(target)


def layout(tmp, source, kernel):
    pinned(tmp, "k27/kc27-layout.py", "scripts/fileset_kc.py", "configs/kc-keep.txt")
    check_surface_kernel(kernel)
    sp.run([sys.executable, "-I", tmp / "k27/kc27-layout.py", source, kernel,
            "--write", tmp / "seg.sh"], check=True)
    return json.loads((tmp / "seg.json").read_text())


def code(kc, name):
    seg = next(seg for seg in kc.macho(name)["segments"] if seg["name"] == "__TEXT_EXEC")
    return kc.data[seg["fileoff"]:seg["fileoff"]+seg["filesize"]]


def check_code(original, linked):
    """Require identical executable bytes for every retained extension."""
    if not original or original != linked:
        raise ValueError("changed kext executable bytes")


def addresses(kernel):
    """Read the *actual* linked addresses, independent of an earlier layout."""
    data = kernel.read_bytes()
    ncmds, size = struct.unpack_from("<II", data, 16)
    off, segments = 32, {}
    for _ in range(ncmds):
        cmd, length = struct.unpack_from("<II", data, off)
        if length < 8 or off + length > 32 + size:
            raise ValueError("invalid load command in KC kernel")
        if cmd == 0x19:
            name, va = struct.unpack_from("<16sQ", data, off+8)
            segments[name.rstrip(b"\0").decode("ascii")] = va
        off += length
    return segments


def linker_args(tmp):
    # Execute only the newly generated layout from the pinned Git object.
    return sp.check_output(["bash", tmp / "seg.sh"], text=True).strip()


def matches(segments, flags):
    expected = {}
    for word in flags.split():
        if word.startswith("-Wl,-segaddr,"):
            _, _, name, address = word.split(",")
            expected[name] = int(address, 16)
    return {"__TEXT", "__TEXT_EXEC", "__KLDDATA", "__DATA"} <= expected.keys() and all(
        segments.get(name) == value for name, value in expected.items())


def profile(m3, m4):
    if m3 and m4:
        raise ValueError("select only one kernel profile")
    if m4:
        return M4_KERNEL, M4_COLLECTION, ["--surface-m4"]
    if m3:
        return M3_KERNEL, M3_COLLECTION, ["--surface-m3"]
    return KERNEL, COLLECTION, ["--surface-m2", "--kc-test"]


def build(tmp, source, m3=False, m4=False):
    kernel, _, flags = profile(m3, m4)
    # Bootstrapping from the standalone kernel can change segment lengths.
    # Recalculate once from the first KC link, then require convergence.
    hint = BUILD / "kernel-surface.macho"
    if m4 and M3_KERNEL.is_file():
        hint = kernel if kernel.is_file() else M3_KERNEL
    layout(tmp, source, hint)
    for _ in range(2):
        env = dict(os.environ, XNU_KC_SEGADDRS=linker_args(tmp))
        sp.run(["bash", "kernel/build-xnu-x1e.sh", *flags],
               check=True, cwd=ROOT, env=env)
        placement = layout(tmp, source, kernel)
        if matches(addresses(kernel), linker_args(tmp)):
            return link(tmp, source, placement, m3, m4)
    raise ValueError("kernel segment addresses did not converge after two links")


def link(tmp, source, placement=None, m3=False, m4=False):
    kernel, collection, _ = profile(m3, m4)
    if placement is None:
        placement = layout(tmp, source, kernel)
    if not matches(addresses(kernel), linker_args(tmp)):
        raise ValueError("stale kernel layout, use kc.py build")
    pinned(tmp, "scripts/kc-build.py", "scripts/kc_native.py", "scripts/kc_reloc.py")
    builder = tmp / "scripts/kc-build.py"
    module = {"__name__": "surface_link", "__file__": str(builder)}
    # The upstream CLI calls main unconditionally. Use just its linker.
    exec(compile(builder.read_text().rsplit("\nmain()", 1)[0], builder, "exec"), module)
    module.update(placement)
    # Keep native stack bounds checks and original page-size references.
    module["kc_reloc"].patch_stack_checks = lambda words: {}
    if module["KEPT_POINTER_REBINDS"]:
        raise ValueError("unexpected kext pointer overrides")
    output = tmp / "kernel.kc"
    module["build"](SimpleNamespace(kc=source, kernel=kernel, output=output, keep=ROOTS, native=[]))
    sp.run([sys.executable, ROOT / "kernel/kc_fix_subtype.py", output], check=True)
    parse = module["fileset_kc"].Kernelcache
    old, new = parse(source.read_bytes()), parse(output.read_bytes())
    if set(new.entries) != MEMBERS:
        raise ValueError("unexpected fileset membership")
    for name in new.entries.keys() - {"com.apple.kernel"}:
        check_code(code(old, name), code(new, name))
    bounds = {}
    for name in [AMFI, "com.apple.kext.CoreTrust", "com.apple.security.AppleImage4", "com.apple.kec.pthread"]:
        const = next(s for s in new.macho(name)["segments"] if s["name"] == "__DATA_CONST")
        bounds[name] = [const["va"], const["va"] + const["size"]]
    record = {"source": PIN, "const": bounds, "kernel": digest(kernel), "fileset": digest(output),
              "members": sorted(new.entries)}
    output.replace(collection)
    (collection.parent / "record.json").write_text(json.dumps(record, indent=2) + "\n")
    print(f"Verified {len(new.entries)} fileset members in {collection.name}")


def verify(m3=False, m4=False):
    kernel, collection, _ = profile(m3, m4)
    record = (collection.parent / "record.json").read_bytes()
    rec = json.loads(record)
    if (rec["source"] != PIN or rec["kernel"] != digest(kernel) or
            rec["fileset"] != digest(collection) or rec["members"] != sorted(MEMBERS)):
        raise ValueError("rebuild the matched KC kernel and fileset")
    symbols = check_surface_kernel(kernel)
    expected = {"_load_init_program", "_amfi_interface_register", "_amfi_core_entitlements_register",
                "_trust_cache_runtime_init", "_surface_m2_root_stage", "_initproc", "_cs_native4k_page_checks"}
    if m4:
        expected.update({"_surface_m4_stage", "_surface_m4_result", "_surface_m4_work",
                         "_surface_m4_ipi", "_surface_m4_ticks", "_surface_m4_sgi",
                         "_armcpu_core_timer", "_armcpu_core_sgi", "_armcpu_smp_seen_mpidr",
                         "_armcpu_smp_step", "_armcpu_smp_fail", "_armcpu_smp_psci_rc"})
    elif "_surface_m4_stage" in symbols:
        raise ValueError("unexpected M4 kernel")
    if m3:
        expected.update({"_surface_m3_wait_pid", "_surface_m3_wait_status"})
    elif "_surface_m3_wait_pid" in symbols:
        raise ValueError("unexpected M3 kernel")
    if not expected.issubset(symbols) or {"_source_corecrypto14_bootstrap", "_source_pthread_bootstrap"} & symbols.keys():
        raise ValueError("expected the native provider kernel")
    return symbols, rec["const"], record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("fetch", "build", "link", "verify"))
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--m4", action="store_true", help="build the Surface SMP diagnostic")
    group.add_argument("--m3", action="store_true", help="use the separate Surface M3 kernel and output")
    args = parser.parse_args()
    work = profile(args.m3, args.m4)[1].parent
    work.mkdir(parents=True, mode=0o700, exist_ok=True)
    WORK.mkdir(parents=True, mode=0o700, exist_ok=True)
    source = WORK / "kc27.bin"
    with tempfile.TemporaryDirectory(dir=work) as tmpdir:
        tmp = Path(tmpdir)
        if args.action == "fetch" and not source.exists():
            fetch(tmp, source)
        if digest(source) != PIN:
            raise ValueError("expected the pinned 26B123 vma2 collection")
        if args.action == "build":
            build(tmp, source, args.m3, args.m4)
        elif args.action == "verify":
            verify(args.m3, args.m4)
            print("Verified matching Surface kernel and fileset")
        elif args.action == "link":
            link(tmp, source, m3=args.m3, m4=args.m4)
            verify(args.m3, args.m4)


if __name__ == "__main__":
    main()
