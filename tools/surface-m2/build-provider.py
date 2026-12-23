#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Local verification only. Use a separately obtained Apple source checkout.

No downloads, KEXT extraction or changes to the input repositories. Compile
the C sources of the upstream kernel target against the same SDK as k27.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import runpy
import shutil
import subprocess as sp
import tempfile

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build/surface-m2"
APPLE = "9612a959abb6eac0aac3ee6a7245c46365c9d81b"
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
          "-DKERNEL=1", "-DKERNEL_PRIVATE=1", "-DBUILDKERNEL=1", "-DCC_USE_ASM=0", "-DCC_DISABLE_RSAKEYGEN=1",
          "-D__PTRAUTH_INTRINSICS__=1", "-fptrauth-function-pointer-type-discrimination",
          "-Wno-deprecated-declarations", "-Wno-incompatible-library-redeclaration", "-Wno-reserved-identifier",
          "-Wno-framework-include-private-from-public", "-fno-caret-diagnostics", "-fno-diagnostics-show-note-include-stack"]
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
               "scripts/seal-source-crypto-kernel.py", "scripts/kernel_target.py")
        if args.finish:
            if args.output.name != "kernel-surface-crypto.macho":
                parser.error("unexpected verification kernel name")
            # The pinned UniXNU build step supplies the source kernel's POST
            # integrity field. The runtime POST must still run and succeed.
            sp.run(["python3", work / "upstream/scripts/seal-source-crypto-kernel.py", args.output,
                    "--kernel-args", "-v cpus=1 sheng-smp=0 surface-m2=2"],
                   env=dict(os.environ, UNIXNU_XNU_ARCH="arm64e", UNIXNU_IOS_VERSION="26.0"), check=True)
        else:
            if not args.source or not args.dvm:
                parser.error("need --source and --dvm to compile the local verification archive")
            build(args, work)


if __name__ == "__main__":
    main()
