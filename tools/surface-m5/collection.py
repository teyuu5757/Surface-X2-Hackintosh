#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the separate M5 RAM diagnostics and QEMU-only APFS collection."""
import argparse
import json
from pathlib import Path
import plistlib
import re
import subprocess as sp
import sys
import tempfile
from types import SimpleNamespace

from board import HERE, ROOT, WORK, profile

sys.path.insert(0, str(HERE.parent / "surface-m2"))
import kc

BUNDLE = "org.surfacedarwin.driver.SurfaceHost"
DISPLAY = "org.surfacedarwin.driver.SurfaceDisplay"
AES = "org.surfacedarwin.driver.SurfaceVirtualAES"
AES_COMPAT = "com.x1e.driver.SoftwareAES"
AES_EAN = "com.x1e.driver.EAN"
AES_SOURCE = HERE.parent / "stage1-kc/native-aes/X1ESoftwareAES.cpp"
ROOTS = kc.ROOTS + (HERE / "keep.txt").read_text().split()
# Original providers for the installed macOS guest only. Include their
# unmodified dependencies, without declaring devices the board lacks.
VM_SERVICES = ["com.apple.driver." + name for name in
               ("AppleVPKeyStore", "AppleVPCredentialManager", "AppleS8000AES")]
SOURCE = kc.WORK / "kc27.bin"
KERNEL = WORK / "kernel-surface-m5.macho"


def inputs(port, aes_probe=False, aes_compat=False, *, display=False):
    if aes_probe and aes_compat:
        raise ValueError("choose one AES profile")
    if (aes_probe or aes_compat) and port != 2:
        raise ValueError("AES profiles require QEMU")
    names = ["SurfaceHost.cpp", "SurfaceUSB.h", "keep.txt", "collection.py", "board.py"]
    if port == 2:
        names.append("VirtInput.inc")
    if display:
        if port != 2 or aes_probe or aes_compat:
            raise ValueError("GOP display requires the standard virtual APFS guest")
        names.extend(["SurfaceDisplay.cpp", "SurfaceScanout.h",
                      "../stage1-kc/native-display/IOMobileFramebufferABI.h"])
    if port == 3:
        names.extend(["StorageMapper.inc","Stream.h","Dma.h","Resume.h"])
    if aes_probe:
        names.extend(["SurfaceVirtualAES.cpp", "../stage1-kc/native-aes/IOAESAcceleratorABI.h"])
    if aes_compat:
        names.extend(["../stage1-kc/native-aes/" + name for name in
                      ("X1ESoftwareAES.cpp", "IOAESAcceleratorABI.h", "X1EBlockModes.hpp")])
    return {name: kc.digest(HERE / name) for name in names}


def xhci_header(tmp):
    repo = ROOT / "refs/lenzhang_UniXNU-xiaomipad8pro"
    revision = "223b22cc92e5acff648c715b906cb41df5c450a1"
    generator, abi = tmp/"xhci-abi.py", tmp/"abi.json"
    for dest, rel in [(generator, "tooling/k27/xhci-abi.py"),
                      (abi, "data/usb-xhci/abi-26C5035r-mac17j.json")]:
        dest.write_bytes(sp.check_output(["git","-C",repo,"show",revision+":"+rel]))
    sp.run([sys.executable,"-I",generator,"header","--abi",abi,"--out",tmp],check=True)
    slots = json.loads(abi.read_text())["slots"]
    if len(slots) != 427:
        raise ValueError("wrong xHCI ABI")
    return slots


def resolve_slots(obj, slots):
    # Resolve the generated declaration names only in our own object. The
    # fileset linker checks the inherited targets against the pinned vma2 KC.
    inherited = {}
    for _,_,symbol in slots:
        for prefix in ("__ZN","__ZNK"):
            base = prefix+"22AppleUSBHostController"
            if symbol.startswith(base):
                inherited[prefix+"12AppleUSBXHCI"+symbol[len(base):]] = symbol
    changes = []
    for name in sp.check_output(["llvm-nm","-u",obj],text=True).split():
        match = re.search(r"opaque(\d+)_",name)
        if match:
            changes.append((name,slots[int(match[1])][2]))
        elif name in inherited:
            changes.append((name,inherited[name]))
    pairs = obj.with_suffix(".map")
    pairs.write_text("".join(f"{old} {new}\n" for old,new in changes))
    sp.run(["llvm-objcopy","--redefine-syms="+str(pairs),obj],check=True)


def compile_object(path, port, unit, source=None):
    if source is not None and (port != 2 or source != AES_SOURCE or unit != "X1ESoftwareAES"):
        raise ValueError("upstream AES source is for the QEMU compatibility profile only")
    # Use the flags from this precise k27 build, not a host SDK or a saved argv.
    recipe = KERNEL.parent / "kernel-el2/obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json"
    record = json.JSONDecoder().raw_decode(recipe.read_text())[0]
    cmd = []
    it = iter(record["arguments"])
    obj = path / (unit+".o")
    for arg in it:
        if arg in ("-o", "-MF", "-MJ", "-MT", "-MQ"):
            next(it)
        elif arg == "-Xclang":
            value = next(it)
            if not value.startswith("-W"):
                cmd.extend([arg, value])
        elif arg == record["file"]:
            cmd.append(str(source if source is not None else HERE / (unit+".cpp")))
        elif not (arg in ("-MD", "-MMD", "-MP", "-g") or arg.startswith("-W")):
            cmd.append(arg)
    cmd.extend(["-o", str(obj), "-Wall", "-Werror", "-Wno-unused-parameter",
                "-Wno-deprecated-declarations", "-Wno-missing-designated-field-initializers",
                "-Wno-c99-designator", "-Wno-reorder-init-list", "-Wno-deprecated-enum-enum-conversion",
                "-Wno-unused-private-field", "-Wno-deprecated-volatile", f"-DM5_PORT={port}"])
    if unit == "SurfaceHost" and port >= 2:
        slots = xhci_header(path)
        cmd.extend(["-I",str(path),"-isystem",str(WORK/"headers")])
    sp.run(cmd, cwd=record["directory"], check=True)
    if unit == "SurfaceHost" and port >= 2:
        resolve_slots(obj,slots)
    (path / "objects.json").write_text(json.dumps([str(obj)]))


def compile_aes(path, compat=False):
    path.mkdir()
    if compat:
        # Reuse the repository's upstream source and metadata, without EAN.
        name, bundle, entry = "X1ESoftwareAES", AES_COMPAT, "_x1e_native_aes"
        compile_object(path, 2, name, source=AES_SOURCE)
    else:
        name, bundle, entry = "SurfaceVirtualAES", AES, "_surface_aes"
        compile_object(path, 2, name)
    libraries = {"com.apple.kpi." + k: "18.0.0" for k in
                 ("bsd", "iokit", "libkern", "mach", "private", "unsupported")}
    family = "com.apple.iokit.IOCryptoAcceleratorFamily"
    libraries[family] = "1.0.0"
    spec = path / "aes.json"
    spec.write_text(json.dumps({
        "name": name, "bundle": bundle, "version": "1.0.0",
        "objects": str(path / "objects.json"), "libraries": libraries,
        "start": entry + "_start", "stop": entry + "_stop",
        "personalities": {name: {"CFBundleIdentifier": bundle, "IOClass": name,
            "IOProviderClass": "IOResources", "IOResourceMatch": "IOBSD",
            "IOMatchCategory": name, "IOProbeScore": 1000}},
        "vtable": {"class": name, "base": "IOAESAccelerator", "base_kext": family,
                   "slots": 285, "ignore_slots": [16]},
    }))
    return spec


def compile_display(path):
    path.mkdir()
    compile_object(path, 2, "SurfaceDisplay")
    family = "com.apple.iokit.IOMobileGraphicsFamily"
    libraries = {"com.apple.kpi." + name: "18.0.0" for name in
                 ("bsd", "iokit", "libkern", "mach", "private", "unsupported")}
    libraries.update({family: "1.0.0", "com.apple.iokit.IOAVFamily": "1.0.0",
                      "com.apple.iokit.IOSurface": "1.0"})
    spec = path / "display.json"
    spec.write_text(json.dumps({
        "name": "SurfaceDisplay", "bundle": DISPLAY, "version": "1.0.0",
        "objects": str(path / "objects.json"), "libraries": libraries,
        "start": "_surface_display_start", "stop": "_surface_display_stop",
        "personalities": {
            "SurfaceGOP": {"CFBundleIdentifier": DISPLAY, "IOClass": "AppleParavirtGPU",
                           "IOProviderClass": "IOPlatformDevice",
                           "IONameMatch": "paravirtualizedgraphics,gpu"},
            "SurfaceDisplay": {"CFBundleIdentifier": DISPLAY, "IOClass": "AppleParavirtDisplay",
                               "IOProviderClass": "AppleParavirtGPU"}},
        "vtable": {"class": "SurfaceDisplay", "base": "IOMobileFramebufferLegacy",
                   "base_kext": family, "slots": 483, "ignore_slots": [16]}}))
    return spec


def compile_bridge(path, port):
    compile_object(path, port, "SurfaceHost")
    personalities = {"SurfaceHost": {
        "IOClass": "SurfaceHost", "CFBundleIdentifier": BUNDLE,
        "IOResourceMatch": "IOBSD", "IOMatchCategory": "SurfaceHost", "IOProviderClass": "IOResources"}}
    overrides = []
    if port >= 2:
        personalities["SurfaceXHCI"] = {
            "IOClass": "SurfaceXHCI", "IOProviderClass": "SurfaceHost",
            "CFBundleIdentifier": BUNDLE, "IOProbeScore": 1000}
        if port == 2:
            for protocol in (1, 2):
                personalities[f"SurfaceBootHID{protocol}"] = {
                    "IOClass": "IOUSBHostHIDDevice", "IOProviderClass": "IOUSBHostInterface",
                    "CFBundleIdentifier": "com.apple.driver.usb.IOUSBHostHIDDevice",
                    "bInterfaceClass": 3, "bInterfaceSubClass": 1, "bInterfaceProtocol": protocol,
                    "HIDDefaultBehavior": "", "IOProbeScore": 10000}
                usage = 6 if protocol == 1 else 2
                personalities[f"SurfaceHIDEvent{protocol}"] = {
                    "IOClass": "IOHIDEventDriver", "IOProviderClass": "IOHIDInterface",
                    "CFBundleIdentifier": "com.apple.iokit.IOHIDFamily",
                    "IOParentMatch": {"IOProviderClass": "IOUSBHostHIDDevice"},
                    "DeviceUsagePairs": [{"DeviceUsagePage": 1, "DeviceUsage": usage}],
                    "HIDDefaultBehavior": "", "IOProbeScore": 1000}
        overrides.append({"class":"SurfaceXHCI","base":"AppleUSBXHCI",
             "base_kext":"com.apple.driver.usb.AppleUSBXHCI","slots":427,"ignore_slots":[16]})
    deps = {"com.apple.kpi." + name: "18.0.0" for name in
            ("bsd", "iokit", "libkern", "mach", "private", "unsupported")}
    deps["com.apple.driver.usb.AppleUSBXHCI"] = "1.2"
    # IOUSBHostFamily is already required by AppleUSBXHCI. Listing it a
    # second time for private lookup makes inherited methods ambiguous.
    spec = path / "host.json"
    spec.write_text(json.dumps({"name": "SurfaceHost", "bundle": BUNDLE, "version": "1.0.0",
        "objects": str(path / "objects.json"), "start": "_surface_host_start",
        "stop": "_surface_host_stop", "libraries": deps, "personalities": personalities,
        "vtable": overrides}))
    return spec


def link(tmp, target, port, build=False, aes_probe=False, apfs=False, aes_compat=False):
    if (apfs or aes_probe or aes_compat) and port != 2:
        raise ValueError("APFS providers require the QEMU controller")
    sources = inputs(port, aes_probe, aes_compat, display=apfs)
    roots = ROOTS + VM_SERVICES if apfs or aes_probe or aes_compat else ROOTS
    kc.verify(m4=True)
    if kc.digest(SOURCE) != kc.PIN:
        raise ValueError("unknown 26B123 vma2")
    kc.pinned(tmp, "k27/kc27-layout.py", "scripts/fileset_kc.py", "scripts/kc-build.py",
              "scripts/kc_native.py", "scripts/kc_reloc.py")
    (tmp / "configs").mkdir()
    (tmp / "configs/kc-keep.txt").write_text("\n".join(roots) + "\n")
    def layout(kernel):
        sp.run([sys.executable, "-I", tmp / "k27/kc27-layout.py", SOURCE, kernel,
                "--write", tmp / "seg.sh"], check=True)
    if build:
        import os
        layout(kc.M4_KERNEL)
        for _ in range(2):
            sp.run(["bash", "tools/stage1-kernel/build-xnu-x1e.sh", "--surface-m5"], cwd=ROOT,
                   env=dict(os.environ, XNU_KC_SEGADDRS=kc.linker_args(tmp)), check=True)
            layout(KERNEL)
            if kc.matches(kc.addresses(KERNEL), kc.linker_args(tmp)):
                break
    else:
        layout(KERNEL)
    if not kc.matches(kc.addresses(KERNEL), kc.linker_args(tmp)):
        raise ValueError("M5 kernel layout mismatch")
    specs = [compile_bridge(tmp, port)]
    native = {BUNDLE}
    if apfs:
        specs.append(compile_display(tmp / "display"))
        native.add(DISPLAY)
    if aes_probe:
        specs.append(compile_aes(tmp / "aes"))
        native.add(AES)
    elif aes_compat:
        specs.append(compile_aes(tmp / "aes", compat=True))
        native.add(AES_COMPAT)
    builder = tmp / "scripts/kc-build.py"
    mod = {"__name__": "surface_link", "__file__": str(builder)}
    exec(compile(builder.read_text().rsplit("\nmain()", 1)[0], builder, "exec"), mod)
    mod.update(json.loads((tmp / "seg.json").read_text()))
    mod["kc_reloc"].patch_stack_checks = lambda words: {}
    if mod["KEPT_POINTER_REBINDS"]:
        raise ValueError("unexpected pointer changes")
    parse = mod["fileset_kc"].Kernelcache
    original = parse(SOURCE.read_bytes())
    info = next(s for s in original.segments if s["name"] == "__PRELINK_INFO")["sections"][0]
    at = info["fileoff"]
    payload = original.data[at:at + info["size"]].split(b"\0")[0]
    entries = plistlib.loads(payload)["_PrelinkInfoDictionary"]
    required = mod["dependency_closure"](entries, roots) & set(original.entries)
    if set(roots) - required:
        raise ValueError("missing providers: " + repr(set(roots) - required))
    out = tmp / "m5.kc"
    mod["build"](SimpleNamespace(kc=SOURCE, kernel=KERNEL, output=out, keep=roots, native=specs))
    sp.run([sys.executable, ROOT / "tools/stage1-kc/kc_fix_subtype.py", out], check=True)
    new = parse(out.read_bytes())
    if set(new.entries) != required | {"com.apple.kernel"} | native:
        raise ValueError("wrong member set")
    for name in required:
        kc.check_code(kc.code(original, name), kc.code(new, name))
    record = dict(kernel=kc.digest(KERNEL), source=kc.PIN, fileset=kc.digest(out),
                  port=port, members=sorted(new.entries), inputs=sources)
    out.replace(target / "m5.kc")
    (target / "record.json").write_text(json.dumps(record, sort_keys=True, indent=2) + "\n")
    print("Verified", len(new.entries), "members for", target.name)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--build-kernel", action="store_true")
    group = ap.add_mutually_exclusive_group(required=True)
    group.add_argument("--usb", type=Path)
    group.add_argument("--storage", type=Path, help="opt in to active URS0 with measured IORT aperture")
    group.add_argument("--virt", action="store_true")
    group.add_argument("--virt-apfs", action="store_true", help="QEMU macOS guest with Apple VM services")
    group.add_argument("--virt-aes-probe", action="store_true", help="QEMU only, test software AES. Current guests panic on hardware key requests")
    group.add_argument("--virt-aes-compat", action="store_true", help="QEMU only, upstream software AES with synthetic keys")
    args = ap.parse_args()
    if args.virt_apfs or args.virt_aes_probe or args.virt_aes_compat:
        port, dest = 2, WORK / ("virt-aes-compat" if args.virt_aes_compat else
                                "virt-aes-probe" if args.virt_aes_probe else "virt-apfs")
    else:
        port, dest = profile(args)
    dest.mkdir(parents=True, exist_ok=True, mode=0o700)
    with tempfile.TemporaryDirectory(dir=dest) as tmp:
        link(Path(tmp), dest, port, args.build_kernel, aes_probe=args.virt_aes_probe,
             apfs=args.virt_apfs, aes_compat=args.virt_aes_compat)
