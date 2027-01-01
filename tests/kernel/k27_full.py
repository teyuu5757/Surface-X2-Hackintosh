# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Observe the unmodified linked kernel in TCG through a private QMP socket."""
import hashlib
import json
import os
import re
import socket
import struct
import time

from build_x1e_adt import adt_node, u64
from verify_stage1 import parse_adt
from surface_adt import OUTPUT


def stop_before_userspace(client, path, address, proc, deadline):
    """Set a QEMU execution breakpoint before starting TCG.

    Use a private Unix socket and GDB's Z1 packet. No instruction bytes in
    the guest are changed. QMP independently checks the stopped PC and state.
    """
    client.settimeout(3)
    while True:
        try:
            client.connect(str(path))
            break
        except (FileNotFoundError, ConnectionRefusedError):
            if proc.poll() is not None or time.monotonic() >= deadline:
                raise RuntimeError("QEMU did not open the local debug socket")
            time.sleep(0.01)

    def send(packet):
        client.sendall(b"$" + packet + b"#%02x" % (sum(packet) & 255))
        if client.recv(1) != b"+":
            raise RuntimeError("QEMU did not acknowledge the debugger request")

    send(f"Z1,{address:x},4".encode())
    if client.recv(6, socket.MSG_WAITALL) != b"$OK#9a":
        raise RuntimeError("QEMU rejected the pre-userspace breakpoint")
    client.sendall(b"+")
    send(b"c")


def build_test_disk(sample):
    """N4KROOT v1 with one inert byte and an eight-byte cross-page read."""
    if not 0 < sample < 1 << 64:
        raise ValueError("expected a nonzero 64-bit sample")
    disk = bytearray(16384)
    struct.pack_into("<8sII4Q", disk, 0, b"N4KROOT", 1, 2, 4096, 1, 8192, 4100)
    struct.pack_into("<Q", disk, 8192 + 4092, sample)
    return bytes(disk)


def virt_adt(data, ramdisk=False, manifest=None, trust=False):
    """All VM-specific metadata is confined to the temporary QEMU tree."""
    root = parse_adt(data)
    if ramdisk:
        memory = root["children"]["chosen"]["children"]["memory-map"]["props"]
        if set(memory) != {"name"}:
            raise ValueError("expected an empty memory-map")
        memory["RAMDisk"] = bytes(16)
    if trust and manifest is None:
        raise ValueError("TrustCache requires a fileset fixture")
    if manifest is not None:
        if not ramdisk or not manifest:
            raise ValueError("missing fileset boot inputs")
        chosen = root["children"]["chosen"]
        # VirtualMac2,1 values from the 26B123 BuildManifest. No host identity,
        # security-policy overrides or persistent firmware state.
        chosen["props"].update({
            "chip-id": struct.pack("<I", 0xfe00), "board-id": struct.pack("<I", 0x20),
            "security-domain": struct.pack("<I", 1), "unique-chip-id": os.urandom(8),
            "osenvironment": b"main\0", "crypto-hash-method": b"sha2-384\0",
            "boot-manifest-hash": hashlib.sha384(manifest).digest(),
        })
        for name in ("manifest-properties", "asmb"):
            chosen["children"][name] = parse_adt(adt_node(name))
        if trust:
            memory["TrustCache"] = bytes(16)
    bus = root["children"]["arm-io"]
    intc = bus["children"]["intc"]["props"]
    # virt GICv3, one CPU, just its RD + SGI frames. Match the test in virt-gic.inc.
    bus["props"]["ranges"] = struct.pack("<3Q", 0, 0x08000000, 0xC0000)
    intc["reg"] = struct.pack("<4Q", 0, 0x10000, 0xA0000, 0x20000)
    intc["redistributor-stride"] = u64(0x20000)

    def encode(node):
        props = node["props"].copy()
        name = props.pop("name").rstrip(b"\0").decode("ascii")
        return adt_node(name, props.items(), [encode(n) for n in node["children"].values()])

    return encode(root)


def provider_state(read, goal, sample=None):
    """Read only milestone counters and presence flags. Never read PRNG state."""
    if goal not in ("crypto", "timer", "pthread", "root-search", "root-mount", "checkpoint"):
        raise ValueError(f"unknown provider test {goal}")
    stage = read("_surface_m2_crypto_stage")
    if stage != 4:
        return False, f"crypto_stage={stage}"
    status = read("_source_corecrypto14_status")
    published = read("_crypto_init", 1) == 1 and bool(read("_g_crypto_funcs", 8))
    ready = read("_prng_ready") == 1
    kmem = bool(read("_ks_rng_ctx", 8))
    ok = status == 0 and published and ready and kmem
    report = (f"crypto_stage={stage} provider_status={status} registered={int(published)} "
              f"prng_ready={int(ready)} kmem_ready={int(kmem)}")
    if goal != "crypto":
        gic = read("_armcpu_gic_ready")
        ticks = read("_armcpu_timer_interrupts", 8)
        phase = read("_armcpu_irq_phase")
        ok = ok and gic == 1 and ticks > 0 and phase == 0
        report += f" gic_ready={gic} timer_irqs={ticks} irq_phase={phase}"
    if goal in ("pthread", "root-search", "root-mount", "checkpoint"):
        # EARLY_BOOT publishes both callback tables. BSD's pthread_init then
        # allocates the global hash table and a synchronization cleanup call.
        registered = (read("_source_pthread_status") == 0 and bool(read("_pthread_functions", 8))
                      and bool(read("_surface_pt_pthread_kern", 8)))
        initialized = bool(read("_pth_glob_hashtbl", 8)) and bool(read("_psynch_thcall", 8))
        ok = ok and registered and initialized
        report += f" pthread_registered={int(registered)} pthread_initialized={int(initialized)}"
    if goal == "checkpoint":
        stopped = read("_surface_m2_checkpoint")
        if stopped == 2 or read("_debugger_panic_str", 8):
            raise ValueError("console diagnostic failed")
        ok = ok and stopped == 1 and not read("_rootvnode", 8) and not read("__ZZ13IOFindBSDRootE13mountAttempts")
        report += f" checkpoint={stopped}"
    if goal in ("root-search", "root-mount"):
        # The function-local static counts entries after the IOBSD wait.
        attempts = read("__ZZ13IOFindBSDRootE13mountAttempts")
        vnode = bool(read("_rootvnode", 8))
        ok = ok and attempts > 0
        report += f" root_searches={attempts} root_vnode={int(vnode)}"
    if goal == "root-mount":
        phase = read("_surface_m2_root_stage")
        error = read("_surface_m2_root_error")
        md0 = read("_rootdevice") == int.from_bytes(b"md0\0", "little")
        match = phase == 4 and bool(sample) and read("_surface_m2_root_sample", 8) == sample
        ok = ok and vnode and md0 and not error and match
        report += (f" md0={int(md0)} root_stage={phase} root_errno={error}"
                   f" readonly_mockfs={int(phase in (3, 4))} file_match={int(match)}")
    return ok, report


def observe(sock, log, symbols, deadline, goal="full", sample=None, kc_test=None, screenshot=None):
    # Use the actual relocation from DarwinBoot, not an assumed physical base.
    mapping = re.search(rb"DARWINBOOT: ARM64 va=(0x[0-9a-f]+) pa=(0x[0-9a-f]+) args=(0x[0-9a-f]+)", log, re.I)
    if not mapping:
        raise ValueError("missing DarwinBoot relocation")
    va, pa, args = (int(field, 16) for field in mapping.groups())

    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as client:
        client.settimeout(3)
        client.connect(str(sock))
        with client.makefile("rwb") as stream:
            def request(cmd, **kwargs):
                stream.write(json.dumps(dict(execute=cmd, arguments=kwargs)).encode() + b"\n")
                stream.flush()
                while True:
                    reply = json.loads(stream.readline())
                    if "event" not in reply:
                        if "error" in reply:
                            raise RuntimeError(reply["error"])
                        return reply["return"]

            def monitor(command):
                return request("human-monitor-command", **{"command-line": command})

            def read(name, size=4):
                addr = pa + symbols[name] - va
                if addr % size or not pa <= addr <= args - size:
                    raise ValueError(f"{name} outside the loaded kernel")
                unit = {1: "b", 4: "w", 8: "g"}[size]
                line = monitor(f"xp /1{unit}x {addr:#x}")
                return int(line.split(":")[1].strip(), 16)

            if "QMP" not in json.loads(stream.readline()):
                raise ValueError("missing QMP greeting")
            request("qmp_capabilities")
            if kc_test:
                return kc_test.observe(request, monitor, read, log, symbols, deadline, sample)
            last = None
            while time.monotonic() < deadline:
                value = read("_surface_m2_stage")
                ok, detail = True, ""
                if value == 3 and goal != "full":
                    ok, detail = provider_state(read, goal, sample)
                state = f"QMP surface_m2_stage={value} {detail}".rstrip()
                if state != last:
                    log.extend(f"\n{state}\n".encode())
                    last = state
                if goal == "root-mount":
                    status = request("query-status")
                    if status["running"]:
                        time.sleep(0.05)
                        continue
                    if status["status"] == "shutdown":
                        raise RuntimeError("guest shut down before the BSD breakpoint")
                if value == 3 and ok:
                    regs = monitor("info registers")
                    pc = re.search(r"PC=([0-9a-f]+)", regs, re.I)
                    if pc and "EL2t" in regs and va <= int(pc[1], 16) < va + args - pa:
                        if goal == "checkpoint":
                            from kc_guest import console
                            request("stop")
                            buf = console(read, monitor)
                            if b"SURFACE M2 PASS" not in buf or b"stopped before root search" not in buf:
                                raise ValueError("missing final checkpoint on the console")
                            request("screendump", filename=str(sock.parent / "checkpoint.ppm"))
                            target = screenshot or OUTPUT.with_name("checkpoint.ppm")
                            target.write_bytes((sock.parent / "checkpoint.ppm").read_bytes())
                            log.extend(b"QMP SURFACE M2 PASS console=1 root_searches=0 root_vnode=0 panic=0\n")
                        if goal == "root-mount":
                            if int(pc[1], 16) != symbols["_bsd_utaskbootstrap"]:
                                raise RuntimeError("guest did not stop at bsd_utaskbootstrap")
                            if read("_debugger_panic_str", 8):
                                raise RuntimeError("guest panic before BSD user bootstrap")
                            log.extend(b"QMP stopped before bsd_utaskbootstrap, no kernel panic\n")
                        log.extend(f"QMP EL2t PC={pc[1]} arm_vm_init returned, scope={goal}\n".encode())
                        return True
                if goal != "full" and request("query-status")["status"] == "shutdown":
                    break
                time.sleep(0.05)
    return False
