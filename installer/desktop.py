#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Stage the upstream 26C60 live APFS boot for QEMU or the measured Surface."""
import argparse
import json
import os
from pathlib import Path
import plistlib
import re
import runpy
import shutil
import subprocess as sp
import sys
import tempfile
import zlib

sys.path[:0] = [str(Path(__file__).resolve().parents[1] / folder) for folder in ("kernel", "userspace", "platform/smp")]
import collection as col
import package as pkg
import system_image as system
from board import ROOT, WORK, profile
from build_x1e_adt import adt_node, build_adt, cstr, u32, u64
from desktop_disk import fingerprint
from package import F, profiles

VERSION = runpy.run_path(str(ROOT / "platform/version.py"))

WORKSPACE_JOB = "Library/LaunchDaemons/org.droidvm.run.0.plist"


def workspace_job():
    # DroidVM TODO.md at the collection's pinned revision documents this
    # first-login recovery. Its stage-gpu-plugin.py --run job waits for the
    # GUI domain, allows loginwindow another 120 seconds and starts missing
    # workspace agents. The prepared xnulinux account has UID 501.
    command = """sleep 60
until /bin/launchctl print gui/501 >/dev/null 2>&1 && [ "$(/usr/bin/stat -f %u /dev/console)" = 501 ]; do sleep 5; done
sleep 120
[ "$(/usr/bin/stat -f %u /dev/console)" = 501 ] || exit 0
for pair in Dock:com.apple.Dock.agent Finder:com.apple.Finder SystemUIServer:com.apple.SystemUIServer.agent; do
    process=${pair%%:*}
    label=${pair#*:}
    if ! /usr/bin/pgrep -u 501 -x "$process" >/dev/null 2>&1; then
        echo "DroidVM workspace: starting $label"
        /bin/launchctl kickstart "gui/501/$label"
    fi
done
"""
    return plistlib.dumps({"Label": "org.droidvm.run.0", "RunAtLoad": True,
                           "ProgramArguments": ["/bin/sh", "-c", command]}, fmt=plistlib.FMT_XML)


def workspace_copy(image, destination, report, layout):
    """Install the upstream one-shot job on a separate local prepared image."""
    if (os.path.lexists(destination) or
            not destination.resolve().is_relative_to(WORK.resolve())):
        raise ValueError("choose a new local M5 workspace-copy directory")
    source = fingerprint(image)
    staged = Path(tempfile.mkdtemp(prefix="workspace-", dir=destination.parent))
    disk = staged / "mac.img"
    attached = False
    try:
        sp.run(["/bin/cp", "-c", image, disk], check=True)
        if disk.samefile(image) or disk.stat().st_nlink != 1 or system.inspect(disk, partition_ids=True) != layout:
            raise ValueError("invalid writable image copy")
        for name in ("mac.conf", "trustcache.bin"):
            shutil.copyfile(image.parent / name, staged / name)
        info = system.plist("hdiutil", "attach", "-nomount", "-noverify", "-plist", "-imagekey",
                            "diskimage-class=CRawDiskImage", "-blocksize", str(layout["sector"]), str(disk.resolve()))
        attached = True
        whole = system.unique(e["dev-entry"] for e in info["system-entities"]
                              if e.get("content-hint") == "GUID_partition_scheme")
        if not re.fullmatch(r"/dev/disk[0-9]+", whole):
            raise ValueError("unexpected image attachment")
        try:
            root, boot, roles = system.attached_group(whole[5:], layout)
            if (root, boot) != (report["root"], report["boot"]):
                raise ValueError("unexpected image volume group")
            dev = roles["Data"]["DeviceIdentifier"]
            base = Path(tempfile.mkdtemp())
            mounted = False
            try:
                sp.run(["diskutil", "mount", "-mountPoint", base, dev], check=True, stdout=sp.DEVNULL)
                mounted = True
                meta = system.plist("diskutil", "info", "-plist", dev)
                if (not base.samefile(meta["MountPoint"]) or os.statvfs(base).f_flag & os.ST_RDONLY or
                        system.guid(meta["VolumeUUID"]) != system.guid(roles["Data"]["APFSVolumeUUID"]) or
                        not (base / "Users/xnu/.skipbuddy").is_file()):
                    raise ValueError("wrong Data mount or missing upstream test account")
                job = base / WORKSPACE_JOB
                if (os.path.lexists(job) or not job.parent.is_dir() or job.parent.is_symlink() or
                        base.resolve() not in job.parent.resolve().parents):
                    raise ValueError("unsafe workspace job destination")
                with tempfile.NamedTemporaryFile() as plist:
                    plist.write(workspace_job())
                    plist.flush()
                    sp.run(["sudo", "-n", "install", "-o", "0", "-g", "0", "-m", "0644", plist.name, job], check=True)
                if job.stat().st_uid != 0 or job.read_bytes() != workspace_job():
                    raise ValueError("workspace job readback failed")
            finally:
                if mounted:
                    sp.run(["diskutil", "unmount", dev], check=True, stdout=sp.DEVNULL)
                base.rmdir()
        finally:
            sp.run(["hdiutil", "detach", whole], check=True, stdout=sp.DEVNULL)
            attached = False
        if fingerprint(image) != source or system.inspect(disk, partition_ids=True) != layout:
            raise ValueError("prepared source or GPT changed")
        staged.rename(destination)
    finally:
        if staged.exists() and not attached:
            shutil.rmtree(staged)


def image_metadata(image, metadata):
    """Confirm the disk prepared by xnulinux still has the installer volume group."""
    report = json.loads((metadata / "volumes.json").read_text())
    layout = system.inspect(image, partition_ids=True)
    if report["build"] != "26C60" or layout["sector"] != 512:
        raise ValueError("26C60 desktop requires the matching 512-byte macOS disk")
    for role in ("isc", "system"):
        if layout[role]["container"] != report[role]["container"]:
            raise ValueError("prepared disk container differs from the installed source")
    conf = dict(line.split("=", 1) for line in (image.parent / "mac.conf").read_text().splitlines())
    if (system.guid(conf["ROOT_UUID"]) != report["root"] or
            system.guid(conf["BOOT_UUID"]) != report["boot"] or conf["MACOS"] != "27.3"):
        raise ValueError("xnulinux mac.conf does not match the installed volume group")
    cache = metadata / "system.trustcache"
    if system.check_cache(cache) != (report["cache"], report["entries"]):
        raise ValueError("trust cache differs from the installed build")
    return report, layout, cache.read_bytes()


def check_prepared(image, report, layout):
    with system.readonly(image, layout["sector"]) as whole:
        root, boot, roles = system.attached_group(whole, layout)
        if (root, boot) != (report["root"], report["boot"]):
            raise ValueError("wrong System/Data volume group")
        required = {
            "System": ("usr/lib/dyld", "usr/lib/libLaunchServicesSupport.dylib"),
            "Preboot": ("Cryptexes/OS/System/Library/dyld/dyld_shared_cache_arm64e", "Cryptexes/App"),
            "Data": ("Library/GPUBundles/XnuCpuMetal.bundle/Contents/MacOS/XnuCpuMetal",
                     "Library/LaunchDaemons/xnulinux.preboot.plist"),
        }
        for role, paths in required.items():
            dev = roles[role]["DeviceIdentifier"]
            with tempfile.TemporaryDirectory() as mp:
                sp.run(["diskutil", "mount", "readOnly", "-mountPoint", mp, dev],
                       check=True, stdout=sp.DEVNULL)
                try:
                    base = Path(mp)
                    if not all((base / path).exists() for path in paths):
                        raise ValueError("incomplete upstream " + role + " preparation")
                    if role == "System":
                        version = plistlib.loads((base / "System/Library/CoreServices/SystemVersion.plist").read_bytes())
                        if version["ProductBuildVersion"] != report["build"]:
                            raise ValueError("prepared disk is the wrong macOS build")
                finally:
                    sp.run(["diskutil", "unmount", dev], check=True, stdout=sp.DEVNULL)


def identity(report):
    path = col.DESKTOP / "machine.env"
    if not path.exists():
        fields = runpy.run_path(str(ROOT / "installer/gen-identity.py"))["new_identity"]()
        fields.update(X1E_ROOT_UUID=report["root"], X1E_BOOT_UUID=report["boot"])
        with path.open("x") as stream:
            stream.writelines(f"{key}={value}\n" for key, value in fields.items())
        path.chmod(0o600)
    stored = dict(line.split("=", 1) for line in path.read_text().splitlines())
    if (stored["X1E_ROOT_UUID"], stored["X1E_BOOT_UUID"]) != (report["root"], report["boot"]):
        raise ValueError("desktop identity belongs to a different installed volume group")
    return path


def own_ids(path):
    """27.3-0.1.6: the identities of the copy for the internal disk (installer/internal_image.py)."""
    ids = json.loads(path.read_text())
    names = [system.guid(ids[key]) for key in ("root", "boot", "system", "isc")]
    if len(set(names)) != len(names):
        raise ValueError("an identity is there twice")
    return ids


def boot_tree(record, report, port, seed=None, *, radios=False, own=None):
    path = identity(report)
    fields = dict(line.split("=", 1) for line in path.read_text().splitlines())
    if own:
        # The same machine with the volumes of the internal disk.
        if {own["root"], own["boot"]} & {report["root"], report["boot"]}:
            raise ValueError("the internal disk's volumes have the external disk's identities")
        fields.update(X1E_ROOT_UUID=own["root"], X1E_BOOT_UUID=own["boot"])
    fields["X1E_MACHINE_ENV"] = str(path)
    previous = {key: os.environ.get(key) for key in fields}
    try:
        os.environ.update(fields)
        source = profiles.parse_adt(build_adt(window_gib=F.gib, for_kc=True, lp_sip0=0x802,
            include_ramdisk=False, identity="Mac17,11", display_gamut="sRGB"))
    finally:
        for key, value in previous.items():
            if value is None:
                os.environ.pop(key, None)
            else:
                os.environ[key] = value
    # The same upstream chosen/product properties on the measured Surface or
    # the existing QEMU Surface controller. No X1E peripheral register nodes.
    hardware = profiles.parse_adt(profiles.tree(F, record, virt=port == 2, seed=seed))
    chosen = source["children"]["chosen"]["props"]
    for name in ("random-seed", "dram-base", "dram-size", "darwinboot-memory-size"):
        chosen[name] = hardware["children"]["chosen"]["props"][name]
    chosen["darwinboot-memory-size"] = u64(WINDOW_MIB << 20)
    chosen.pop("darwinboot-memory-outside", None)
    chosen["surface-memory-beside"] = b"".join(u64(at) + u64(size) for at, size in MEMORY_BESIDE[port])
    if port == 2:
        chosen["darwinboot-memory-outside"] = bytes(32 * 16)        # the loader writes down what is free (tests/storage/VirtBoard.h reads it)
    source["props"]["compatible"] = hardware["props"]["compatible"]
    for name in ("cpus", "psci", "arm-io"):
        source["children"][name] = hardware["children"][name]
    source["children"]["arm-io"]["children"]["gpu"] = profiles.parse_adt(
        adt_node("gpu", [("compatible", cstr("paravirtualizedgraphics,gpu")), ("surface-gop", u32(1))]))
    # 27.3-0.5.1: programs ask MobileGestalt whether there is a neural engine, and it looks here. The entry is upstream's (Guoguang, build_x1e_adt.py). The
    # NPU's driver takes it away again where nobody answers for the engine (drivers/npu/SurfaceNpu.cpp).
    source["children"]["arm-io"]["children"]["ane"] = profiles.parse_adt(
        adt_node("ane", [("device_type", cstr("ane")), ("compatible", cstr("ane,t8132")), ("ane-type", u32(0xd0))]))

    if radios:
        if port != 3 or len(chosen.get("mac-address-bluetooth0", b"")) != 6:
            raise ValueError("missing physical Bluetooth identity")
        # The UART worker updates this initial identity with HCI Read BD_ADDR.
        source["children"]["arm-io"]["children"]["bluetooth"] = profiles.parse_adt(
            adt_node("bluetooth", [("device_type", cstr("bluetooth")),
                                   ("compatible", cstr("qcom,wcn7850-bt")),
                                   ("transport-encoding", u32(1)), ("transport-speed", u32(115200)),
                                   ("local-mac-address", chosen["mac-address-bluetooth0"])]))

    def encode(node):
        props = node["props"].copy()
        name = props.pop("name").rstrip(b"\0").decode("ascii")
        return adt_node(name, props.items(), [encode(child) for child in node["children"].values()])

    return encode(source)


USB_TRACE_ARG = "IOUSBHostFamily-debug=0x4"
SAM_ARG = "surface-m61=1"
# After a kernel panic the machine stands still for so many seconds before it restarts (kernel/patches/xnu-x1e/0002). Without this it
# restarts at once and leaves no record, which looks like a loss of power: 27.3-0.0.22 to 27.3-0.1.1 looked for one.
PANIC_ARG = "x1e-panic-wait=10"
# The memory that macOS gets, in MiB (boot/SurfaceWindow.h, SURFACE_LARGE).
WINDOW_MIB = 13310
# Where there is more, below the window, and not in one piece: the GiB before it and the two below 4 GiB. The kernel keeps a place for these pages (start, bytes), and
# takes over what the firmware's map says is free, some seconds after the desktop is there (platform/MoreMemory.h). The emulator has 3 GiB below its window.
MEMORY_BESIDE = {3: ((0x880000000, 1 << 30), (0x80000000, 2 << 30)), 2: ((0x40000000, 3 << 30),)}
# AirDrop's interface, awdl0 (drivers/wifi/X1EWifiAwdl.cpp). Upstream starts with it as well.
AIRDROP_ARG = "x1e-awdl=1"
# The system comes from the internal disk (drivers/storage/SurfaceNVMe.cpp, drivers/usb/SurfaceHost.cpp).
OWN_ARG = "surface-disk-root=1"


def own_args(args, layout, own):
    """The two stores by the identity of their containers: the numbers of the partitions are made by Windows, after this was built."""
    for key, name in (("system", "root"), ("isc", "isc")):
        old = f" surface-m5-{name}-media={layout[key]['partition']}"
        if args.count(old) != 1:
            raise ValueError("unexpected arguments")
        args = args.replace(old, f" surface-m5-{name}-media={system.guid(own[key])}")
    return args + " " + OWN_ARG


VIRT_TIMEOUTS = (("lock", 40), ("lock-panic", 40), ("ticket-lock", 40), ("debug-ack", 100))


def page_args(port):
    """SURFACE_PAGES=16 in the environment: a start with pages of 16 KB (kernel/patches/surface-desktop/0038). For the Surface it takes a second
    word, SURFACE_PAGES_TRIAL=1, as long as they have not shown themselves there: such a version can only be on trial (start_update.py), so the next
    start has 4 KB again. 0038-pages-of-16-KB.md beside the patch has the list of what was made ready."""
    wish = os.environ.get("SURFACE_PAGES", "")
    if wish not in ("", "4", "16"):
        raise ValueError("SURFACE_PAGES is 4 or 16")
    if wish == "16" and port != 2 and os.environ.get("SURFACE_PAGES_TRIAL") != "1":
        raise ValueError("pages of 16 KB on the Surface only for a version on trial: SURFACE_PAGES_TRIAL=1")
    return " surface-pages=16" if wish == "16" else ""


def stay_args(port):
    """SURFACE_STAY=1 in the environment: the emulator starts with the shorter way into the kernel (kernel/patches/surface-desktop/0039). On the Surface it is switched
    while the system runs, debug.surface_stay_sp1, and is off at the start."""
    return " surface-stay=1" if os.environ.get("SURFACE_STAY") == "1" and port == 2 else ""


def boot_args(layout, port, *, usb_trace=False, sam=False):
    # The upstream compatibility arguments, with the Surface counter frequency
    # and UUIDs of the two prepared APFS physical stores.
    # DroidVM's host-scheduled vCPUs use longer lock and debugger IPI timeouts.
    # QEMU TCG needs the same allowance; Surface runs directly on its CPUs.
    # Each limit has a name of its own. Until 27.3-1.0.8 only the first was longer, and a mutex (lock-panic) or a ticket lock that waited for a processor the
    # Mac did not run for 0.7 s ended the emulator's system. A lock that never comes free still does, after half a minute.
    timeouts = "".join(f" ml-timeout-{name}-scale={times}" for name, times in VIRT_TIMEOUTS) if port == 2 else ""
    if usb_trace and port != 3:
        raise ValueError("USB trace requires Surface boot storage")
    args = (F.args.replace(" rd=md0", "") + f" m4-mib={WINDOW_MIB} surface-m5=6 vc-text=1 rootauth=0"
            " amfi_get_out_of_my_way=1 lp-sip0=2050 droidvm-display-hz=60"
            f" droidvm-timebase-hz=19200000{timeouts}"
            " k27-deny-exec=/usr/libexec/mobileactivationd,/usr/libexec/ospredictiond"
            f" surface-m5-root-media={layout['system']['partition']}"
            f" surface-m5-isc-media={layout['isc']['partition']}") + page_args(port) + stay_args(port)
    if port == 3:
        args += " " + PANIC_ARG
    # On 26C60 this emits the prepared TRBs and transfer events for every
    # controller, including the boot disk. Only enable for a collection run.
    if sam:
        if port != 3 or usb_trace:
            raise ValueError("SAM requires physical storage with USB trace off")
        return args + " " + SAM_ARG + " " + AIRDROP_ARG
    return args + (" " + USB_TRACE_ARG if usb_trace else "")


def evidence(base, port, *, urs1=False, sam=False):
    if sam and not urs1:
        raise ValueError("SAM requires the dual-port desktop")
    if urs1 and port != 3:
        raise ValueError("URS1 requires Surface boot storage")
    raw = (base / "record.json").read_bytes()
    record = json.loads(raw)
    required = {col.BUNDLE, col.DISPLAY, col.AES_COMPAT, col.AES_EAN, col.CPU_METAL, col.ETHERNET}
    if urs1:
        required.update({"com.apple.driver.usb.AppleUSBHub", "com.apple.driver.usb.IOUSBHostHIDDevice",
                         "com.apple.driver.usb.AppleUSBHostCompositeDevice", "com.apple.iokit.IOHIDFamily"})
    if sam:
        required.update((*(b for b in col.TABLET_BUNDLES if b != col.SAM), col.WIFI))
    if (record["source"] != col.DESKTOP_PIN or record["kernel"] != col.kc.digest(col.DESKTOP_KERNEL) or
            record.get("sam", False) is not sam or (col.SAM in record["members"]) != sam or
            record.get("urs1", False) is not urs1 or
            record["port"] != port or not required.issubset(record["members"]) or
            record["fileset"] != col.kc.digest(base / "m5.kc") or
            record["inputs"] != col.inputs(port, display=True, desktop=True, sam=sam)):
        raise ValueError("unmatched 26C60 desktop collection")
    return raw


# 27.3-0.1.11. The system takes our camera extension, which nobody but this machine has signed, only in a start in which it accepts such parts
# (CSR_ALLOW_UNTRUSTED_KEXTS, one more bit; measured by Guoguang on 27.3). Afterwards it stays accepted, and every other start has the
# protection as before. So the menu has a second way into the same system while --camera-once is given; it is never the default.
ONCE = ("lp-sip0=2050", "lp-sip0=2051")


def once_args(args):
    if args.split().count(ONCE[0]) != 1:
        raise ValueError("unexpected protection in the start arguments")
    return args.replace(ONCE[0], ONCE[1])


def header(base, tree, cache, args, own=None, once=False):
    """OWN: tree and arguments for the internal disk. One loader serves both disks. ONCE: also the start that registers the cameras."""
    second = "" if not own else (f'STATIC CONST CHAR16 SurfaceOwnArgs[] = L"{own[1]}";\n'
                                 f'#define SURFACE_OWN_TREE_CRC {zlib.crc32(own[0])}U\n')
    if once:
        second += f'#define SURFACE_OWN_ONCE 1\nSTATIC CONST CHAR16 SurfaceOnceArgs[] = L"{once_args(own[1])}";\n'
    return (pkg.m3.array("SurfaceM5Trust", cache) + "#define SURFACE_M5_DESKTOP 1\n" + second +
            f'STATIC CONST CHAR16 SurfaceM5Args[] = L"{args}";\n' +
            f'#define SURFACE_M5_KERNEL_CRC {zlib.crc32((base / "m5.kc").read_bytes())}U\n' +
            f'#define SURFACE_M5_TREE_CRC {zlib.crc32(tree)}U\n')


def entry(name, title, path, where):
    return f'''[[entry]]
id = "{name}"
title = "{title}"
type = "efi"
path = "{path}"
find = "{where}"
enabled = true
'''.encode("ascii")


def stage(esp, base, port, tree, cache, args, *, urs1=False, sam=False, once=False):
    if sam != (SAM_ARG in args.split()) or (sam and (not urs1 or USB_TRACE_ARG in args.split())):
        raise ValueError("unmatched SAM desktop arguments")
    if urs1 and port != 3:
        raise ValueError("URS1 requires Surface boot storage")
    if USB_TRACE_ARG in args.split() and not urs1:
        raise ValueError("USB trace requires the dual-controller desktop")
    if (esp.exists() or esp.is_symlink() or
            not esp.resolve().is_relative_to(col.DESKTOP.resolve())):
        raise ValueError("Stage into a new local 26C60 build directory")
    loader = (base / "efi/DarwinBoot.efi").read_bytes()
    gpu = sam and bool(col.gpu_firmware())
    if (b" m7-gpu=0x%x" in loader) != gpu:
        raise ValueError("M7 evidence and desktop collection disagree")
    for marker in (b" m61-acpi=0x%x", b" m61-raw=0x%x", b" m61-bad=0x%x", b" m6-board=0x%x", b" m6-pci=0x%x", b" m6-map=0x%x", b" m6-net=0x%x", b" m6-win=0x%x", b" m6-dma=0x%x", b" m6-desc=0x%x", b" m6-skip=0x%x", b" m66-crc=0x%x"):
        if (marker in loader) != sam:
            raise ValueError("wrong SAM loader")
    if (loader.count(cache) != 1 or (args + "\0").encode("utf-16-le") not in loader or
            "SURFACE-M5 APFS before EBS".encode("utf-16-le") not in loader):
        raise ValueError("wrong desktop EFI")
    config = pkg.menu(port).replace(b'initrd = "m5.img"\n', b"").replace(pkg.args(port).encode(), args.encode())
    title = b'M5 macOS 27.3 (26C60)' + (b' + URS1 USB' if urs1 else b'')
    if gpu:
        title = VERSION["TITLE"].encode() + b' - macOS 26C60'
        config = config.replace(b'Surface Pro 2076 - M5', b'Surface Pro 13-inch, 12th Edition')
    elif sam:
        title = b'M6 macOS 27.3 (26C60) + USB + Tablet r15'
        config = config.replace(b'Surface Pro 2076 - M5', b'Surface Pro 2076 - M6')
    config = re.sub(rb'(?m)^title = "M5 [^"]+"$', b'title = "' + title + b'"', config)
    if config.count(b"[[entry]]") != 1 or b'id = "m5"' not in config:
        raise ValueError("expected a single desktop")
    # 27.3-0.1.6: what is on the other disk, shown only while it is there (boot/patches/unixnu-find-volume.patch).
    own = OWN_ARG in args.split()
    config += entry("windows", "Windows", "/EFI/Microsoft/Boot/bootmgfw.efi", "other") if own else entry(
        "own", title.decode() + " (internal disk)", "/EFI/BOOT/BOOTAA64.EFI", "own")
    if once:
        if not own or (once_args(args) + "\0").encode("utf-16-le") not in loader:
            raise ValueError("the loader does not know the start for the cameras")
        config += ('[[entry]]\nid = "camera"\ntitle = "macOS, once, to register the cameras (one protection off)"\ntype = "xnu"\npath = "m5.kc"\n'
                   f'args = "{once_args(args)}"\nenabled = true\n').encode("ascii")
    kernel = (base / "m5.kc").read_bytes() if gpu else b""
    # The driver that WindowServer and the programs load, by a name with this version.
    if gpu and ("M7 r8 recovery".encode("utf-16-le") in loader or
                VERSION["TURNIP"].encode() + b"\0" not in kernel or b"TurnipMetalDevice\0" not in kernel):
        raise ValueError("expected the GPU's driver of this version in the kernel")
    with tempfile.TemporaryDirectory(dir=esp.parent) as tmp:
        folder = Path(tmp) / "esp"
        boot = folder / "EFI/BOOT"
        menu = folder / pkg.MENU
        boot.mkdir(parents=True)
        menu.mkdir(parents=True)
        shutil.copyfile(base / "efi/UniXNU.efi", boot / "BOOTAA64.EFI")
        (menu / "DarwinBoot.efi").write_bytes(loader)
        (menu / "unixnu.toml").write_bytes(config)
        shutil.copyfile(base / "m5.kc", menu / "m5.kc")
        (menu / "m5.kc.adt").write_bytes(tree)
        (menu / "m5.kc.trustcache").write_bytes(cache)
        shutil.copyfile(col.kc.BUILD / "License-corecrypto.txt", folder / "License-corecrypto.txt")
        files = {p.relative_to(folder).as_posix() for p in folder.rglob("*") if p.is_file()}
        (folder / "SHA256SUMS").write_text(pkg.sums(folder, files))
        folder.rename(esp)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, help="mac.img produced by upstream mk-macvm-disk.sh")
    parser.add_argument("--metadata", type=Path, default=WORK / "verified")
    devices = parser.add_mutually_exclusive_group()
    devices.add_argument("--virt", action="store_true")
    devices.add_argument("--storage", type=Path, help="measured URS0 Windows report")
    parser.add_argument("--urs1", action="store_true", help="use the dual-controller Surface desktop collection")
    parser.add_argument("--sam", action="store_true", help="M6 tablet desktop including SAM battery and external power")
    parser.add_argument("--own", type=Path, help="ids.json of the copy for the internal disk: the loader serves both disks")
    parser.add_argument("--stage-own", type=Path, help="with --own: new local directory for the internal disk's own partition")
    parser.add_argument("--camera-once", action="store_true", help="with --own: the internal disk's menu also has the start that registers the camera extension")
    parser.add_argument("--usb-trace", action="store_true", help="record verbose native 26C60 USB transfers for a diagnostic boot")
    actions = parser.add_mutually_exclusive_group()
    actions.add_argument("--verify", action="store_true")
    actions.add_argument("--stage", type=Path, help="new local ESP directory, no device writes")
    actions.add_argument("--identity-only", action="store_true", help="prepare the private identity before compiling the KC")
    actions.add_argument("--workspace-copy", type=Path, help="new local prepared image with the upstream first-login workspace job")
    options = parser.parse_args()
    if options.sam and (not options.urs1 or options.usb_trace):
        parser.error("--sam requires --storage and --urs1 without --usb-trace")
    if options.urs1 and (not options.storage or options.workspace_copy or options.identity_only):
        parser.error("--urs1 requires a --storage desktop build")
    if options.usb_trace and not options.urs1:
        parser.error("--usb-trace requires --storage and --urs1")
    os.umask(0o077)
    report, layout, cache = image_metadata(options.image, options.metadata)
    check_prepared(options.image, report, layout)
    if options.workspace_copy:
        workspace_copy(options.image, options.workspace_copy, report, layout)
        print("Verified upstream workspace job on a separate prepared disk")
        raise SystemExit(0)
    if options.identity_only:
        col.DESKTOP.mkdir(mode=0o700, exist_ok=True)
        identity(report)
        print("Verified private desktop identity")
        raise SystemExit(0)
    if not (options.virt or options.storage):
        parser.error("choose --virt or --storage")
    port, target = profile(options)
    base = col.DESKTOP / ("virt-apfs" if port == 2 else target.name)
    record = evidence(base, port, urs1=options.urs1, sam=options.sam)
    args = boot_args(layout, port, usb_trace=options.usb_trace, sam=options.sam)
    if options.stage_own and not options.own:
        parser.error("--stage-own requires --own")
    if options.camera_once and not options.own:
        parser.error("--camera-once requires --own")
    trees = {base / "m5.kc.adt": None}
    own = own_ids(options.own) if options.own else None
    if own:
        trees[base / "m5.kc.own.adt"] = own
    if not (options.verify or options.stage or options.stage_own):
        for path, ids in trees.items():
            path.write_bytes(boot_tree(record, report, port, radios=options.sam, own=ids))
    made = []
    for path, ids in trees.items():
        tree = path.read_bytes()
        seed = profiles.parse_adt(tree)["children"]["chosen"]["props"]["random-seed"]
        if tree != boot_tree(record, report, port, seed, radios=options.sam, own=ids):
            raise ValueError("rebuild the desktop boot inputs")
        made.append((tree, own_args(args, layout, ids) if ids else args))
    text = header(base, made[0][0], cache, args, made[1] if own else None, options.camera_once)
    if not (options.verify or options.stage or options.stage_own):
        (base / "SurfaceM5.h").write_text(text)
    elif (base / "SurfaceM5.h").read_text() != text:
        raise ValueError("rebuild the desktop boot inputs")
    for folder, (tree, words) in zip((options.stage, options.stage_own), made):
        if folder:
            stage(folder, base, port, tree, cache, words, urs1=options.urs1, sam=options.sam, once=options.camera_once and folder == options.stage_own)
    print("Verified original 26C60 desktop inputs for", base.name)
