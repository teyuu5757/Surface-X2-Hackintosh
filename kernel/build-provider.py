#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Local verification only. Use a separately obtained Apple source checkout.

No downloads, KEXT extraction or changes to the input repositories. Compile
the C sources of the upstream kernel target against the same SDK as k27.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import runpy
import shutil
import subprocess as sp
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build/surface-m2"
APPLE = "9612a959abb6eac0aac3ee6a7245c46365c9d81b"
PTHREAD = "1f4f5265b319111142f1bf3a27d4484ef5a98314"
UNIXNU = "60f73051caf28c05c8833412d10a07d5dab2943e"
LLVM = Path("/usr/lib/llvm-21/bin")


def unpack(repo, revision, dest, *paths):
    dest.mkdir()
    with sp.Popen(["git", "-C", repo, "archive", revision, *paths], stdout=sp.PIPE) as git:
        sp.run(["tar", "-xf", "-", "-C", dest], stdin=git.stdout, check=True)
        if git.wait():
            raise SystemExit(f"Missing {revision} in {repo}")


def sources(src, scripts):
    load = runpy.run_path(str(scripts / "pbxproj.py"))["load"]
    objects = load(src / "corecrypto.xcodeproj/project.pbxproj")["objects"]
    parents = {child: k for k, item in objects.items() for child in item.get("children", [])}

    def resolve(k):
        obj = objects[k]
        root = obj["sourceTree"] == "SOURCE_ROOT" or k not in parents
        return (src if root else resolve(parents[k])) / obj.get("path", "")

    target, = [v for v in objects.values() if v.get("isa") == "PBXNativeTarget"
               and v.get("name") == "corecrypto_kext"]
    phase, = [objects[k] for k in target["buildPhases"] if objects[k]["isa"] == "PBXSourcesBuildPhase"]
    inputs = [resolve(objects[k]["fileRef"]) for k in phase["files"]]
    files = [p for p in inputs if p.suffix == ".c"]
    if len(set(files)) != len(files) or len(files) != 631 or src / "corecrypto_kext/corecrypto_kext.c" not in files:
        raise ValueError("Unexpected corecrypto_kext source list")
    if not all(p.is_file() and p.resolve().is_relative_to(src) for p in files):
        raise ValueError("Invalid corecrypto_kext source path")
    return files


def symbols(path, undefined=False):
    flag = "--undefined-only" if undefined else "--defined-only"
    out = sp.check_output([LLVM / "llvm-nm", "--extern-only", "--just-symbol-name", flag, path], text=True)
    return {s for s in out.splitlines() if s.startswith("_")}


def build_pthread(args, work, cc, framework, kernel):
    """Exercise the registered provider in BSD init using real kernel callbacks."""
    src = work / "pthread"
    unpack(args.pthread, PTHREAD, src, "kern", "private", "include")
    with (work / "upstream/patches/libpthread/explicit-kernel-address.patch").open("rb") as patch:
        sp.run(["patch", "-s", "-F", "0", "-p1"], cwd=src, stdin=patch, check=True)
    flags = [*cc, "-DXNU_KERNEL_PRIVATE=1", "-DMACH_KERNEL_PRIVATE=1", "-DMACH_ASSERT=1",
             "-DDEBUG=1", "-D__PTHREAD_EXPOSE_INTERNALS__=1", "-DABSOLUTETIME_SCALAR_TYPE=1",
             "-DNEEDS_SCHED_CALL_T=1"]
    flags += ["-I" + str(d) for d in (src / "private", src / "include", src,
                                     framework / "PrivateHeaders", framework / "Headers")]
    objects = []
    for name in ("kern_init", "kern_support", "kern_synch"):
        obj = work / (name + ".o")
        sp.run([*flags, "-c", src / "kern" / (name + ".c"), "-o", obj], check=True)
        objects.append(obj)
    plain = work / "pthread-plain.a"
    lib = work / "pthread.a"
    sp.run([LLVM / "llvm-ar", "rcs", plain, *objects], check=True)
    # Keep both the k27 shims and libpthread's internal callback storage private.
    sp.run([LLVM / "llvm-objcopy", "--redefine-sym", "_pthread_kern=_surface_pt_pthread_kern",
            "--redefine-sym", "_current_uthread=_surface_pt_current_uthread", plain, lib], check=True)
    # Use the same KERNEL_PRIVATE ABI and startup sections as the kernel itself.
    stage = args.output.resolve().parent.parent
    recipe = stage / "obj/DEVELOPMENT_ARM64_BCM2837/osfmk/DEVELOPMENT/prng_random.o.json"
    record = json.JSONDecoder().raw_decode(recipe.read_text())[0]
    bootstrap = work / "source_pthread_bootstrap.c"
    text = (stage / "xnu/bsd/kern" / bootstrap.name).read_text()
    if text.count('"519.120.4"') != 1:
        raise ValueError("Unexpected k27 source pthread metadata")
    bootstrap.write_text(text.replace('"519.120.4"', '"539.100.4"'))
    obj = bootstrap.with_suffix(".o")
    cmd = record["arguments"]
    cmd[cmd.index(record["file"])] = str(bootstrap)
    cmd[cmd.index("-o") + 1] = str(obj)
    sp.run(cmd, cwd=record["directory"], check=True)
    sp.run([LLVM / "llvm-ar", "rcs", lib, obj], check=True)
    defined = symbols(lib)
    missing = symbols(lib, undefined=True) - defined - kernel - {"___dso_handle"}
    if missing or defined & kernel or not {"_pthread_start", "_source_pthread_status",
                                           "_surface_pt_pthread_kern", "_surface_pt_current_uthread"} <= defined:
        raise ValueError(f"Invalid pthread symbols: {sorted(missing | (defined & kernel))}")
    lib.replace(args.output.parent / "pthread.a")
    print("BSD test component ready (libpthread-539.100.4 and k27 bootstrap)")


def build(args, work):
    # Require an actual standalone baseline for the exact set of exported symbols.
    baseline = BUILD / "kernel-surface.macho"
    if not baseline.is_file():
        raise SystemExit("First build --surface-m2 without the provider")
    kernel = symbols(baseline)
    if "_corecrypto_kext_start" in kernel or not {"_surface_m2_stage", "_register_crypto_functions"} <= kernel:
        raise ValueError("Expected the unmodified Surface M2 baseline")
    src = work / "src"
    unpack(args.source, APPLE, src)
    files = sources(src, work / "upstream/scripts")
    include = work / "include/corecrypto"
    include.mkdir(parents=True)
    for header in src.glob("*/corecrypto/*.h"):
        (include / header.name).symlink_to(header)
    framework = args.dvm / "out/x12377/fakeroot/System/Library/Frameworks/Kernel.framework/Versions/A"
    sdk = args.dvm / "toolchains/sdks/ios-sdks/iPhoneOS26.5.sdk"
    # Upstream kernel noasm configuration. Match the ABI of the kernel and its indirect calls.
    cc = [LLVM / "clang", "-target", "arm64e-apple-ios26.0", "-isysroot", sdk,
          "-mkernel", "-ffreestanding", "-fno-builtin", "-fno-stack-check", "-fstack-protector-strong",
          "-std=gnu11", "-fblocks", "-O2", "-fno-vectorize", "-fno-slp-vectorize", "-mno-implicit-float",
          "-DKERNEL=1", "-DKERNEL_PRIVATE=1",
          "-D__PTRAUTH_INTRINSICS__=1", "-fptrauth-function-pointer-type-discrimination",
          "-Wno-deprecated-declarations", "-Wno-incompatible-library-redeclaration", "-Wno-reserved-identifier",
          "-Wno-framework-include-private-from-public", "-fno-caret-diagnostics", "-fno-diagnostics-show-note-include-stack"]
    if args.pthread:
        build_pthread(args, work, cc, framework, kernel)
    cc += ["-DBUILDKERNEL=1", "-DCC_USE_ASM=0", "-DCC_DISABLE_RSAKEYGEN=1"]
    dirs = sorted({h.parent for h in src.rglob("*.h") if "test" not in str(h.relative_to(src)).lower()})
    cc += ["-I" + str(d) for d in (include.parent, framework / "PrivateHeaders", framework / "Headers", *dirs)]

    def compile_one(item):
        index, source = item
        obj = work / f"{index}-{source.stem}.o"
        sp.run([*cc, "-c", source, "-o", obj], check=True)
        return obj

    with ThreadPoolExecutor(args.jobs) as pool:
        objects = list(pool.map(compile_one, enumerate(files)))
    plain = work / "plain.a"
    sp.run([LLVM / "llvm-ar", "rcs", plain, *objects], check=True)

    # The service indicator uses the original C names. Namespace only Mach-O
    # symbols, preserving the compiler's string literals and every POST test.
    conflicts = kernel & symbols(plain)
    if not conflicts or any(not name[1:].isidentifier() for name in conflicts):
        raise ValueError("Unexpected kernel namespace")
    ns = work / "namespace.map"
    ns.write_text("".join(f"{s} _surface_cc_{s[1:]}\n" for s in sorted(conflicts)))
    adapter = compile_one((len(files), Path(__file__).with_name("crypto_kpi.c")))
    rename = [LLVM / "llvm-objcopy", "--redefine-syms", ns]
    sp.run([*rename, adapter], check=True)
    # Interpose only on the provider's registration. The adapter itself calls XNU.
    lib = work / "provider.a"
    sp.run([*rename, "--redefine-sym", "_register_crypto_functions=_surface_m2_register_provider",
            plain, lib], check=True)
    sp.run([LLVM / "llvm-ar", "rcs", lib, adapter], check=True)
    defined = symbols(lib)
    missing = symbols(lib, undefined=True) - defined - kernel
    if missing or defined & kernel:
        raise ValueError(f"Invalid provider symbols: {sorted(missing | (defined & kernel))}")
    shutil.copyfile(src / "License.txt", args.output.parent / "License.txt")
    lib.replace(args.output)
    print(f"Provider ready for local tests ({len(files)} sources, {len(conflicts)} private symbols)")


def main():
    # The kernel build's compatibility flags are specific to its compiler wrapper.
    os.environ.pop("CCC_OVERRIDE_OPTIONS", None)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path)
    parser.add_argument("--pthread", type=Path, help="also build the BSD initialization test component")
    parser.add_argument("--dvm", type=Path)
    parser.add_argument("--jobs", type=int, default=8)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--finish", action="store_true",
                        help="prepare POST metadata for a newly linked verification kernel")
    args = parser.parse_args()
    if args.jobs < 1 or not args.output.resolve().is_relative_to(BUILD.resolve()):
        parser.error("Use positive jobs and an output inside build/surface-m2")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        work = Path(tmp)
        unpack(ROOT / "refs/UniXNU_UniXNU", UNIXNU, work / "upstream", "scripts/pbxproj.py",
               "scripts/seal-source-crypto-kernel.py", "scripts/kernel_target.py",
               "patches/libpthread/explicit-kernel-address.patch")
        if args.finish:
            if args.output.name not in ("kernel-surface-crypto.macho", "kernel-surface-pthread.macho",
                                        "kernel-surface-root.macho", "kernel-surface-checkpoint.macho"):
                parser.error("unexpected verification kernel name")
            # The pinned UniXNU build step supplies the source kernel's POST
            # integrity field. The runtime POST must still run and succeed.
            boot_args = "-v cpus=1 sheng-smp=0 surface-m2=2"
            if args.output.name == "kernel-surface-root.macho":
                boot_args += " rd=md0"
            sp.run(["python3", work / "upstream/scripts/seal-source-crypto-kernel.py", args.output,
                    "--kernel-args", boot_args],
                   env=dict(os.environ, UNIXNU_XNU_ARCH="arm64e", UNIXNU_IOS_VERSION="26.0"), check=True)
        else:
            if not args.source or not args.dvm:
                parser.error("need --source and --dvm to compile the local verification archive")
            build(args, work)


if __name__ == "__main__":
    main()
