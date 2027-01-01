#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Separate QEMU-only profile. Boot the matching offline macOS disk over USB."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
import zlib

sys.path[:0] = [str(Path(__file__).resolve().parents[1] / folder) for folder in ("kernel", "userspace", "platform/smp")]
import package as pkg
import system_image as system
from board import WORK
from collection import DISPLAY
from collection import KERNEL, AES, AES_COMPAT, AES_EAN, BUNDLE, ROOTS, VM_SERVICES, inputs, kc
from package import m3, profiles, F

BASE = WORK / "virt-apfs"
PROBE = WORK / "virt-aes-probe"
COMPAT = WORK / "virt-aes-compat"
DATA = WORK / "virt-data"
ARGS = F.args.replace(" rd=md0", "") + " surface-m5=5"


def variant(probe=False, data_clone=False, compat=False):
    """Return the EFI directory, KC directory and fixed guest arguments."""
    if sum((probe, data_clone, compat)) > 1:
        raise ValueError("AES probe, AES compatibility and Data clone are separate guests")
    if compat:
        return COMPAT, COMPAT, ARGS
    if data_clone:
        return DATA, BASE, ARGS.replace("surface-m5=5", "surface-m5=6")
    return (PROBE, PROBE, ARGS) if probe else (BASE, BASE, ARGS)


def boot_tree(record, report, auth, seed=None):
    root = system.guid(report["root"])
    group = system.guid(report["boot"])
    if root == group:
        raise ValueError("root and volume group must be distinct")
    name = report["snapshot"]
    if hashlib.sha256(auth).hexdigest() != report["auth"]:
        raise ValueError("wrong root hash image")
    body, digest, _ = system.root_parts(auth, name, report["manifest"])
    manifest = bytes.fromhex(report["manifest"])
    if len(manifest) != 48:
        raise ValueError("wrong boot manifest size")
    tree = profiles.parse_adt(profiles.tree(F, record, virt=True, seed=seed))
    if DISPLAY.encode() in record:
        bus = tree["children"]["arm-io"]["children"]
        bus["gpu"] = {"props": {"name": profiles.cstr("gpu"),
                                "compatible": profiles.cstr("paravirtualizedgraphics,gpu"),
                                "surface-gop": profiles.u32(1)}, "children": {}}
    node = tree["children"]["chosen"]
    memory = node["children"]["memory-map"]["props"]
    if memory.pop("RAMDisk") != bytes(16) or memory.get("TrustCache") != bytes(16):
        raise ValueError("unexpected ADT memory map")
    node["props"].update({
        "root-matching": profiles.cstr(
            "<dict><key>IOProviderClass</key><string>IOMedia</string>"
            "<key>IOPropertyMatch</key><dict><key>UUID</key>"
            f"<string>{root}</string></dict></dict>"),
        "boot-uuid": profiles.cstr(group),
        "apfs-preboot-uuid": profiles.cstr(group),
        "root-snapshot-name": profiles.cstr(name),
        "boot-manifest-hash": manifest,
        "system-volume-auth-blob": body,
    })
    node["children"]["secure-boot-hashes"] = profiles.parse_adt(profiles.adt_node(
        "secure-boot-hashes", [("system-volume-auth-blob", body), ("isys", digest)]))
    node["children"]["boot-object-manifests"] = profiles.parse_adt(profiles.adt_node(
        "boot-object-manifests", [("isys", bytes(16))]))

    def encode(n):
        props = n["props"].copy()
        name = props.pop("name").rstrip(b"\0").decode("ascii")
        return profiles.adt_node(name, props.items(), [encode(ch) for ch in n["children"].values()])
    return encode(tree)


def config(probe=False, data_clone=False, compat=False):
    _, _, args = variant(probe, data_clone, compat)
    title = b"VIRT ONLY - AES probe (may panic)" if probe else b"VIRT ONLY - macOS 27.3 USB APFS"
    if data_clone:
        title = b"VIRT ONLY - disposable Data clone"
    elif compat:
        title = b"VIRT ONLY - AES compat (synthetic keys, may panic)"
    return (pkg.menu(2).replace(b"VIRT ONLY - USB readback", title)
            .replace(b'initrd = "m5.img"\n', b"")
            .replace(pkg.args(2).encode(), args.encode()))


def check_members(members, probe=False, compat=False):
    variant(probe=probe, compat=compat)
    required = set(ROOTS + VM_SERVICES + [BUNDLE])
    return (required.issubset(members) and (AES in members) == probe and
            (AES_COMPAT in members) == compat and AES_EAN not in members)


def evidence(image, directory, probe=False, compat=False):
    _, source, _ = variant(probe=probe, compat=compat)
    record = (source / "record.json").read_bytes()
    r = json.loads(record)
    if (r["source"] != kc.PIN or r["kernel"] != kc.digest(KERNEL) or r["port"] != 2 or
            kc.digest(source / "m5.kc") != r["fileset"] or
            (DISPLAY in r["members"]) != (source == BASE) or
            r["inputs"] != inputs(2, probe, compat, display=source == BASE) or
            not check_members(r["members"], probe, compat)):
        raise ValueError("unmatched virtual KC")
    report = json.loads((directory / "volumes.json").read_text())
    layout = system.inspect(image)
    if (layout["sector"] != 512 or any(report[k] != v for k, v in layout.items()) or
            report["build"] not in ("26C60", "26C62")):
        raise ValueError("unexpected system media")
    cache = directory / "system.trustcache"
    if system.check_cache(cache) != (report["cache"], report["entries"]):
        raise ValueError("unexpected trust cache")
    return record, report, cache.read_bytes()


def header(tree, cache, manifest, probe=False, data_clone=False, compat=False):
    _, source, args = variant(probe, data_clone, compat)
    checksum = zlib.crc32((source / "m5.kc").read_bytes())
    prop = b"isys".ljust(32, b"\0") + (16).to_bytes(4, "little") + bytes(16)
    if tree.count(prop) != 1:
        raise ValueError("ambiguous manifest slot")
    slot = tree.index(prop) + 36
    return (m3.array("SurfaceM5Trust", cache) +
            m3.array("SurfaceM5Manifest", manifest) +
            f'#define SURFACE_M5_MANIFEST_SLOT {slot}U\n' +
            f'STATIC CONST CHAR16 SurfaceM5Args[] = L"{args}";\n' +
            f'#define SURFACE_M5_KERNEL_CRC {checksum}U\n#define SURFACE_M5_TREE_CRC {zlib.crc32(tree)}U\n')


def build(image, directory, probe=False, data_clone=False, compat=False):
    base, _, _ = variant(probe, data_clone, compat)
    record, report, cache = evidence(image, directory, probe, compat)
    auth = (directory / "root_hash.img4").read_bytes()
    tree = boot_tree(record, report, auth)
    manifest = system.root_parts(auth,report["snapshot"],report["manifest"])[2]
    base.mkdir(mode=0o700, exist_ok=True)
    (base / "m5.kc.adt").write_bytes(tree)
    (base / "SurfaceM5.h").write_text(header(tree, cache, manifest, probe, data_clone, compat))


def stage(esp, image, directory, probe=False, data_clone=False, compat=False):
    base, source, args = variant(probe, data_clone, compat)
    record, report, cache = evidence(image, directory, probe, compat)
    tree = (base / "m5.kc.adt").read_bytes()
    seed = profiles.parse_adt(tree)["children"]["chosen"]["props"]["random-seed"]
    auth = (directory / "root_hash.img4").read_bytes()
    manifest = system.root_parts(auth,report["snapshot"],report["manifest"])[2]
    if (tree != boot_tree(record, report, auth, seed) or
            (base/"SurfaceM5.h").read_text() != header(tree, cache, manifest, probe, data_clone, compat)):
        raise ValueError("rebuild the APFS boot files")
    loader = (base / "efi/DarwinBoot.efi").read_bytes()
    if (loader.count(cache) != 1 or loader.count(manifest) != 1 or (args + "\0").encode("utf-16-le") not in loader or
            "SURFACE-M5 VIRT APFS before EBS".encode("utf-16-le") not in loader):
        raise ValueError("wrong APFS EFI")
    boot = esp / "EFI/BOOT"
    menu = esp / pkg.MENU
    boot.mkdir(parents=True)
    menu.mkdir()
    shutil.copyfile(base / "efi/UniXNU.efi", boot / "BOOTAA64.EFI")
    (menu / "DarwinBoot.efi").write_bytes(loader)
    (menu / "unixnu.toml").write_bytes(config(probe, data_clone, compat))
    shutil.copyfile(source / "m5.kc", menu / "m5.kc")
    (menu / "m5.kc.adt").write_bytes(tree)
    (menu / "m5.kc.trustcache").write_bytes(cache)
    shutil.copyfile(kc.BUILD / "License-corecrypto.txt", esp / "License-corecrypto.txt")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("image", type=Path)
    ap.add_argument("--metadata", type=Path, default=WORK / "system")
    ap.add_argument("--verify", action="store_true")
    guest = ap.add_mutually_exclusive_group()
    guest.add_argument("--aes-probe", action="store_true", help="Separate QEMU probe. Hardware key requests can panic")
    guest.add_argument("--data-clone", action="store_true", help="QEMU disposable Data volume test only")
    guest.add_argument("--aes-compat", action="store_true", help="Separate QEMU profile with synthetic keys")
    cfg = ap.parse_args()
    os.umask(0o077)
    if not cfg.verify:
        build(cfg.image, cfg.metadata, cfg.aes_probe, cfg.data_clone, cfg.aes_compat)
    else:
        with tempfile.TemporaryDirectory() as tmp:
            stage(Path(tmp) / "esp", cfg.image, cfg.metadata, cfg.aes_probe, cfg.data_clone, cfg.aes_compat)
    print("Verified APFS inputs" if cfg.verify else "Generated private QEMU APFS header")
