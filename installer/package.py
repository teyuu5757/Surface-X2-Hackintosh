#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Create matched M5 inputs, then stage a fresh menu without writing a device."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import tempfile
import zlib

sys.path[:0] = [str(Path(__file__).resolve().parents[1] / folder) for folder in ("kernel", "userspace", "platform/smp")]
from board import ROOT, profile
from collection import AES, AES_COMPAT, AES_EAN, BUNDLE, KERNEL, ROOTS, VM_SERVICES, inputs as bridge_inputs
import diagnostic as m4
import profiles
import build as m3
import kc

MENU = m4.MENU
PID1 = {"init.c": ROOT / "userspace/storage/init.c", "Media.h": ROOT / "drivers/storage/Media.h",
        "SurfaceUSB.h": ROOT / "drivers/usb/SurfaceUSB.h"}
F = profiles.PROFILES[-1]
PROBE = m3.WORK / "probe.bin"
LAUNCH = "org.surfacedarwin.m5.init"


def args(port, *, urs1=False):
    if urs1 and port != 3:
        raise ValueError("URS1 requires the Surface storage diagnostic")
    suffix = " surface-m5-urs1=1" if urs1 else ""
    return F.args + " surface-m5=" + str(port + 1) + suffix


def menu(port, *, urs1=False):
    title = "VIRT ONLY - USB readback" if port == 2 else f"Surface URS{port} - read-only route v2"
    if port == 3:
        title = "Surface URS1 input + URS0 storage" if urs1 else "Surface URS0 - active USB - T5 read v3.5"
    return f'''version = 1
[boot]
timeout = 3
fallback_timeout = 3
default = "m5"
[ui]
console = "text"
title = "Surface Pro 2076 - M5"
[[driver]]
path = "DarwinBoot.efi"
connect = false
enabled = true
[[entry]]
id = "m5"
title = "M5 {title}"
type = "xnu"
path = "m5.kc"
initrd = "m5.img"
args = "{args(port, urs1=urs1)}"
enabled = true
'''.encode("ascii")


def marker():
    return bytes((i*73 + (i >> 8) + 37) & 255 for i in range(8192))


def inputs(base, port):
    rec = (base / "record.json").read_bytes()
    obj = json.loads(rec)
    if (obj["source"] != kc.PIN or obj["kernel"] != kc.digest(KERNEL) or
            obj["port"] != port or kc.digest(base / "m5.kc") != obj["fileset"] or
            set(ROOTS + [BUNDLE]) - set(obj["members"]) or
            set(VM_SERVICES + [AES, AES_COMPAT, AES_EAN]).intersection(obj["members"]) or
            obj["inputs"] != bridge_inputs(port)):
        raise ValueError("unmatched profile or stale M5 kernel collection")
    symbols = kc.check_surface_kernel(KERNEL)
    m4.check_kernel(KERNEL.read_bytes(), symbols)
    path = base / "launchd"
    sp.run(["codesign", "--verify", "--strict", "-R", "=identifier " + LAUNCH, path], check=True)
    meta = sp.check_output(["codesign", "-dvvvv", path], stderr=sp.STDOUT)
    cdhash = re.search(rb"^CDHash=([0-9a-f]{40})$", meta, re.M)
    if not cdhash or b"Page size=4096" not in meta or b"Hash type=sha256" not in meta:
        raise ValueError("wrong launchd signature")
    module = m3.boot_module([bytes.fromhex(cdhash[1].decode()), m3.verify_signature(PROBE, "probe")])
    disk = (base / "m5.img").read_bytes()
    sample = m3.check_disk(disk, path.read_bytes(), PROBE.read_bytes())
    return rec + hashlib.sha256(disk+module).digest(), disk, module, sample, symbols


def header(base, port, disk, tree, module, *, urs1=False):
    crc = zlib.crc32(tree)
    k = zlib.crc32((base / "m5.kc").read_bytes())
    # Each binary accepts its own ADT only. No Surface/virt alternate CRC.
    return (m3.array("SurfaceM5Disk", disk) + m3.array("SurfaceM5Trust", module) +
            f'STATIC CONST CHAR16 SurfaceM5Args[] = L"{args(port, urs1=urs1)}";\n' +
            f'#define SURFACE_M5_KERNEL_CRC {k}U\n#define SURFACE_M5_TREE_CRC {crc}U\n')


def build(base, port, *, urs1=False):
    args(port, urs1=urs1)
    defines = [f"-DM5_PORT={port}"]
    if urs1:
        defines.append("-DM5_URS1_TEST=1")
    with tempfile.TemporaryDirectory(dir=base) as work:
        obj = Path(work) / "init.o"
        path = base / "launchd"
        sp.run(["xcrun","clang","-target","arm64-apple-macos15","-ffreestanding","-fno-builtin",
                "-Wall","-Wextra","-Werror","-Os","-I",ROOT/"userspace/launchd",
                *defines,"-c",PID1["init.c"],"-o",obj], check=True)
        sp.run(["xcrun","ld","-arch","arm64","-static","-segalign","0x4000","-e","_start",
                "-o",path,obj],check=True)
        sp.run(["codesign","-s","-","--force","--pagesize","4096","-i",LAUNCH,"--timestamp=none",path],check=True)
    m3.build_n4kroot_ramdisk(path, PROBE, base / "m5.img")
    rec,disk,module,_,_ = inputs(base, port)
    tree = profiles.tree(F, rec, virt=port==2)
    (base/"m5.kc.adt").write_bytes(tree)
    (base/"m5.kc.trustcache").write_bytes(module)
    (base/"SurfaceM5.h").write_text(header(base,port,disk,tree,module,urs1=urs1))
    hashes = {k: kc.digest(path) for k, path in PID1.items()}
    (base/"sources.json").write_text(json.dumps(hashes))


def sources(base, port, *, urs1=False):
    record,disk,module,sample,symbols = inputs(base,port)
    tree = (base/"m5.kc.adt").read_bytes()
    profiles.check_tree(tree,F,record,virt=port==2)
    if ((base/"m5.kc.trustcache").read_bytes()!=module or
            (base/"SurfaceM5.h").read_text()!=header(base,port,disk,tree,module,urs1=urs1)):
        raise ValueError("M5 header mismatch")
    if json.loads((base/"sources.json").read_text()) != {k: kc.digest(path) for k, path in PID1.items()}:
        raise ValueError("rebuild M5 PID 1")
    driver = (base/"efi/DarwinBoot.efi").read_bytes()
    if any(("SURFACE-M"+str(i)+" before EBS").encode("utf-16-le") in driver for i in (2,3,4)):
        raise ValueError("legacy diagnostic loader")
    if (driver.count(disk)!=1 or driver.count(module)!=1 or (args(port,urs1=urs1)+"\0").encode("utf-16-le") not in driver
            or "SURFACE-M5 before EBS".encode("utf-16-le") not in driver):
        raise ValueError("mismatched EFI variant or RAM disk")
    files = {"License-corecrypto.txt":kc.BUILD/"License-corecrypto.txt"}
    files["EFI/BOOT/BOOTAA64.EFI"] = base/"efi/UniXNU.efi"
    files[MENU+"/DarwinBoot.efi"] = base/"efi/DarwinBoot.efi"
    for f in ("m5.kc","m5.img","m5.kc.adt","m5.kc.trustcache"):
        files[MENU+"/"+f] = base/f
    return files,sample,symbols


def verify(folder, files, port, *, urs1=False):
    extra = {MENU+"/unixnu.toml":menu(port,urs1=urs1), "M5CHECK.BIN":marker()}
    names = set(files) | set(extra)
    if (folder.is_symlink() or any(p.is_symlink() for p in folder.rglob("*")) or
        {p.relative_to(folder).as_posix() for p in folder.rglob("*")} !=
            names | {"SHA256SUMS","EFI","EFI/BOOT",MENU}):
        raise ValueError("unexpected diagnostic contents")
    for name in names:
        if name in extra:
            if (folder/name).read_bytes() != extra[name]:
                raise ValueError(name)
        elif kc.digest(folder/name) != kc.digest(files[name]):
            raise ValueError(name)
    if (folder/"SHA256SUMS").read_text() != sums(folder,names):
        raise ValueError("incorrect checksums")


def sums(folder,names):
    return "".join(f"{kc.digest(folder/name)}  {name}\n" for name in sorted(names))


def stage(base,port,files,*,urs1=False):
    out = base / "diagnostic"
    if out.exists() or out.is_symlink():
        raise FileExistsError("retain the previous diagnostic first")
    with tempfile.TemporaryDirectory(dir=base) as tmp:
        folder = Path(tmp)/"diagnostic"
        for name,source in files.items():
            (folder/name).parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(source,folder/name)
        (folder/MENU/"unixnu.toml").write_bytes(menu(port,urs1=urs1))
        (folder/"M5CHECK.BIN").write_bytes(marker())
        (folder/"SHA256SUMS").write_text(sums(folder,set(files)|{MENU+"/unixnu.toml","M5CHECK.BIN"}))
        verify(folder,files,port,urs1=urs1)
        folder.rename(out)


if __name__=="__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("action",choices=("build","stage","verify"))
    ap.add_argument("--urs1",action="store_true",help="select the independent URS1 input test")
    g=ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--virt",action="store_true")
    g.add_argument("--usb",type=Path)
    g.add_argument("--storage",type=Path)
    opts=ap.parse_args()
    if opts.urs1 and not opts.storage:
        ap.error("--urs1 requires --storage")
    port,directory=profile(opts)
    if opts.action=="build":
        build(directory,port,urs1=opts.urs1)
    else:
        files,_,_=sources(directory,port,urs1=opts.urs1)
        if opts.action=="stage":
            stage(directory,port,files,urs1=opts.urs1)
        verify(directory/"diagnostic",files,port,urs1=opts.urs1)
    print(opts.action, "OK", directory.name)
