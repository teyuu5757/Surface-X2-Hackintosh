#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Prepare only the Linux inputs for the standalone Surface M2 k27 build."""
import argparse
import json
import lzma
import os
from pathlib import Path
import resource
import runpy
import struct
import subprocess as sp
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build/surface-m2"
DVM = BUILD / "linux-dvm"
PIN = "68afa90f8a39b41d1dfbfc30572a0a3b71986007"
LLVM = Path("/usr/lib/llvm-21/bin")


def export(source, version, dest, *paths):
    # Consume immutable objects. Keep generated headers and host tools out of refs/.
    dest.mkdir(parents=True, exist_ok=True)
    with sp.Popen(["git", "-C", source, "archive", version, *paths], stdout=sp.PIPE) as git:
        sp.run(["tar", "-xf", "-", "-C", dest], stdin=git.stdout, check=True)
        if git.wait():
            raise SystemExit(f"Missing {source} at {version}. Run fetch-sources.sh first.")


def runtime(up, tc):
    # Only the runtime selected by LD_KERNEL_LIBS. Never run the installer.
    scripts = up["COMPAT"] / "scripts"
    sys.path.insert(0, str(scripts))
    clt = runpy.run_path(str(scripts / "setup-appleclang.py"))
    meta = clt["LOCK"]["apple"]
    name = clt["KERNEL_RUNTIME"]
    dest = tc / "appleclang/apple-tools" / name
    if dest.is_file() and up["sha256"](dest) == clt["KERNEL_RUNTIME_SHA256"]:
        return
    pkg = up["download"](dict(meta, to=str(tc / "appleclang" / meta["file"])))
    with tempfile.TemporaryDirectory(dir=tc) as tmp, pkg.open("rb") as src:
        src.seek(meta["payload_offset"])
        if src.read(4) != b"pbzx":
            raise ValueError("Expected CLTools PBZX payload")
        flags, = struct.unpack(">Q", src.read(8))
        cmd = ["cpio", "-id", "--quiet", "--no-absolute-filenames", "./" + name, name]
        with sp.Popen(cmd, cwd=tmp, stdin=sp.PIPE) as unpack:
            while flags & 0x1000000:
                flags, length = struct.unpack(">QQ", src.read(16))
                chunk = src.read(length)
                if len(chunk) != length:
                    raise ValueError("Truncated CLTools payload")
                unpack.stdin.write(lzma.decompress(chunk) if chunk.startswith(b"\xfd7zXZ\0") else chunk)
            unpack.stdin.close()
            if unpack.wait() or src.tell() != meta["payload_offset"] + meta["payload_length"]:
                raise ValueError("CLTools extraction failed")
        result = Path(tmp) / name
        if up["sha256"](result) != clt["KERNEL_RUNTIME_SHA256"]:
            raise ValueError("Kernel runtime differs from pinned CLTools")
        dest.parent.mkdir(parents=True, exist_ok=True)
        result.replace(dest)


def compiler(up, jobs):
    spec = up["LOCK"]["toolchain"]
    tc, sdk = DVM / spec["linux"], DVM / spec["sdk"]
    # Pinned sparse checkout. The SDK supplies headers and ARM64 target metadata.
    up["git_pinned"](up["LOCK"]["git"]["ios-sdks"])
    config = tc / "bin/linux-toolchain.json"
    if not config.exists():
        tool = up["COMPAT"] / "scripts/setup-linux.py"
        sources = tc.with_name("linux-sources")
        up["run"](sys.executable, tool, "fetch", "--sources", sources)
        up["run"](sys.executable, tool, "build", "--sources", sources, "--output", tc,
                  "--sdk", sdk, "--jobs", jobs)
    settings = sdk / "SDKSettings.json"
    native = json.loads(config.read_text())
    native.update(spec["bin26"], sdk=str(sdk), sdk_version=json.loads(settings.read_text())["Version"],
                  sdk_settings_sha256=up["sha256"](settings))
    adapters = tc / "bin26"
    adapters.mkdir(exist_ok=True)
    for name in ("xcrun", "target-clang", "target-clang++", "target-iig", "plutil", "ditto"):
        link = adapters / name
        if not link.is_symlink():
            link.symlink_to(up["COMPAT"] / "linux/darwin-tool.py")
    (adapters / "linux-toolchain.json").write_text(json.dumps(native, indent=2) + "\n")
    runtime(up, tc)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--jobs", type=int, default=8)
    args = parser.parse_args()
    if (sys.platform != "linux" or sys.version_info < (3, 11) or args.jobs < 1
            or not (LLVM / "clang").exists() or any(c.isspace() for c in str(ROOT))):
        parser.error("Use Linux with LLVM 21, Python 3.11+, a path without spaces and positive jobs")
    if DVM.is_symlink():
        parser.error("Use an isolated build/surface-m2/linux-dvm directory")
    os.environ.update(PATH=f"{LLVM}:{os.environ['PATH']}", LC_ALL="C.UTF-8")
    export(ROOT / "refs/Droid-VM_macOS-DroidVM", PIN, DVM, "scripts/setup-env.py", "configs/env.lock.json",
           "compat/xnu-linux", "compat/droidvm-linux", "k27/iig", "k27/x12377")
    up = runpy.run_path(str(DVM / "scripts/setup-env.py"))
    lock, x = up["LOCK"], up["X"]
    export(BUILD / "k27", lock["x12377"]["k27_tree"], DVM / "out/k27/xnu")
    export(ROOT / "refs/xnu-12377", lock["git"]["xnu"]["commit"], x / "xnu-m", "EXTERNAL_HEADERS")
    compiler(up, args.jobs)
    for name in ("refer-AvailabilityVersions", "refer-libdispatch", "refer-libplatform"):
        up["git_pinned"](lock["git"][name])
    up["kdk"]()
    up["gunyah_mk"]()
    mk = x / "gunyah-linux.mk"
    host = sp.check_output(["gcc", "-print-multiarch"], text=True).strip()
    text = mk.read_text().replace("/usr/lib/x86_64-linux-gnu/", f"/usr/lib/{host}/")
    if host == "aarch64-linux-gnu":
        # Mach host headers check __arm64__. decomment needs signed char for EOF.
        flag = "override LINUX_HOST_CFLAGS := "
        if text.count(flag) != 1:
            raise ValueError("Unexpected k27 host flags")
        text = text.replace(flag, flag + "-D__arm64__=1 -fsigned-char ")
    mk.write_text(text)
    # Limit generated header size, leaving large downloads and KDK extraction unaffected.
    soft, hard = resource.getrlimit(resource.RLIMIT_FSIZE)
    limit = 256 << 20
    if soft == resource.RLIM_INFINITY or soft > limit:
        resource.setrlimit(resource.RLIMIT_FSIZE, (limit, hard))
    up["fakeroot"](x / "fakeroot", args.jobs)
    print(f"Ready for --surface-m2 with DVM_DIR={DVM}")


if __name__ == "__main__":
    main()
