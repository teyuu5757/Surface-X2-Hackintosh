# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Measure real kext registration and signed EL0 execution through QEMU."""
import re
import struct
import time

import kc

# Match one complete AArch64 SVC #0x80 round trip, excluding IRQs, page faults,
# exceptions from the kernel, and calls that never return to the same ELR.
ERET = rb"Exception return from AArch64 EL2 to AArch64 EL0 PC (0x[0-9a-f]+)\n"
SVC = re.compile(
    rb"Taking exception 2 \[SVC\] on CPU 0\n\.\.\.from EL0 to EL2\n"
    rb"\.\.\.with ESR 0x15/0x56000080\n\.\.\.with SPSR (0x[0-9a-f]+)\n"
    rb"\.\.\.with ELR (0x[0-9a-f]+)\n\.\.\.to EL2 PC 0x[0-9a-f]+ PSTATE 0x[0-9a-f]+\n"
    rb"Exception return from AArch64 EL2 to AArch64 EL0 PC \2\n")
MAX_TRACE = 16 << 20


def dyld_entry(image):
    # Thin, pinned arm64e MH_DYLINKER, __TEXT vmaddr and fileoff both zero.
    if len(image) < 32:
        raise ValueError("short dyld header")
    magic, cpu, sub, kind, count, size = struct.unpack_from("<6I", image)
    if (magic, cpu, sub & 0xffffff, kind) != (0xfeedfacf, 0x100000c, 2, 7) or size > len(image) - 32:
        raise ValueError("expected the signed arm64e dynamic linker")
    offset, pc, text_size = 32, None, 0
    for _ in range(count):
        if offset + 8 > 32 + size:
            raise ValueError("short dyld command")
        cmd, length = struct.unpack_from("<II", image, offset)
        if length < 8 or length & 7 or offset + length > 32 + size:
            raise ValueError("invalid dyld command length")
        if cmd == 5:
            if length != 288 or pc is not None or struct.unpack_from("<II", image, offset+8) != (6, 68):
                raise ValueError("unexpected dyld entry state")
            pc, = struct.unpack_from("<Q", image, offset + 272)
        if cmd == 0x19 and length >= 72 and image[offset+8:offset+15] == b"__TEXT\0":
            va, _, fileoff, text_size = struct.unpack_from("<4Q", image, offset+24)
            if va or fileoff or text_size > len(image):
                raise ValueError("unexpected dyld text layout")
        offset += length
    if offset != 32 + size or not pc or pc % 4 or pc >= text_size:
        raise ValueError("missing dyld entry")
    return pc, text_size


def round_trips(trace, image):
    entry, end = dyld_entry(image)
    match = re.search(ERET, trace)
    if not match:
        return 0, 0
    base = int(match[1], 16) - entry
    if base % 4096 or not 0 < base < (1 << 47) - end:
        return 0, 0
    sites = []
    for event in SVC.finditer(trace, match.end()):
        off = int(event[2], 16) - base
        if (int(event[1], 16) & 15) == 0 and 4 <= off < end and off % 4 == 0:
            if image[off-4:off] == b"\x01\x10\x00\xd4":
                sites.append(off)
    return len(sites), len(set(sites))


def memory(monitor, addr, count):
    if addr < 0xffff000000000000 or addr + count > 1 << 64:
        raise ValueError("bad console pointer")
    data = b""
    for at in range(0, count, 1024):
        part = min(1024, count - at)
        response = monitor(f"x /{part}bx {addr + at:#x}")
        data += bytes(int(v, 16) for v in re.findall(r"0x([0-9a-fA-F]{2})\b", response))
        if len(data) != at + part:
            raise ValueError("short console read")
    return data


def console(read, monitor):
    # Only compare known messages. Never copy the kernel message buffer into
    # the test log. Read it while stopped, using this k27 tree's msgbuf ABI.
    magic, size, cursor, _, ptr = struct.unpack("<4IQ", memory(monitor, read("_msgbufp", 8), 24))
    if magic != 0x63061 or not 0 <= cursor < size <= 1 << 20:
        raise ValueError("bad console ring")
    raw = memory(monitor, ptr, size)
    return raw[cursor:] + raw[:cursor]


def last_text(read, monitor, most=8192):
    """The end of what the kernel has written to the screen (x1e_klog_putc). What it says when it crashes is only there: the message buffer, which console() reads, does
    not get it. From the first line of the kernel on, also when no driver runs yet."""
    place, room, written = read("_x1e_klog_buf", 8), read("_x1e_klog_cap"), read("_x1e_klog_pos")
    if not 0 < room <= 1 << 24:
        raise ValueError("bad ring of the screen's text")
    count = min(most, room, written)
    first = (written - count) % room
    part = min(count, room - first)
    return memory(monitor, place + first, part) + (memory(monitor, place, count - part) if count > part else b"")


NATIVE_MESSAGES = (b"Surface M2 EL2t arm_vm_init returned, stage 3", b"kernel_bootstrap: console_init",
                   b"FIPSPOST_KEXT", b"fipspost_post_integrity", b"all tests PASSED",
                   b"Security policy loaded: Apple Mobile File Integrity (AMFI)",
                   b"Security policy loaded: Seatbelt sandbox policy (Sandbox)",
                   b"BSD root: md0")


def check_native_state(read, bounds, sample, modules, cpus=1):
    for sym, member in (("_amfi", kc.AMFI), ("_libCoreEntitlements", kc.AMFI),
                        ("_img4if", "com.apple.security.AppleImage4"), ("_coretrust", "com.apple.kext.CoreTrust"),
                        ("_pthread_functions", "com.apple.kec.pthread")):
        lo, hi = bounds[member]
        if not lo <= read(sym, 8) < hi:
            raise ValueError(f"{sym} does not point into {member}")
    for sym, width, expected in (
            ("_surface_m2_stage", 4, 3), ("_real_ncpus", 4, cpus), ("_page_size", 4, 4096),
            ("_crypto_init", 1, 1), ("_prng_ready", 4, 1), ("_armcpu_gic_ready", 4, 1),
            ("_trust_cache_static_init", 1, 1), ("_num_static_trust_caches", 4, modules),
            ("_rootdevice", 4, int.from_bytes(b"md0\0", "little")),
            ("_surface_m2_root_stage", 4, 4), ("_surface_m2_root_error", 4, 0),
            ("_surface_m2_root_sample", 8, sample), ("_virt_mac_amfi_launch_permissive", 1, 0),
            ("_debugger_panic_str", 8, 0)):
        if read(sym, width) != expected:
            raise ValueError(f"unexpected {sym}")
    for sym in ("_initproc", "_rootvnode", "_armcpu_timer_interrupts", "_g_crypto_funcs"):
        if not read(sym, 8):
            raise ValueError(f"missing {sym}")


def check_state(read, bounds, sample, pid1):
    check_native_state(read, bounds, sample, int(pid1))
    # The M2 dyld fixture has 16 KiB signatures split into 4 KiB pages.
    if pid1 and (read("_cs_native4k_ready_blobs", 8) < 2 or not read("_cs_native4k_page_checks", 8)):
        raise ValueError("missing signature page checks")


class KCTest:
    def __init__(self, work, bounds, dyld):
        self.bounds = bounds
        self.dyld = dyld
        self.trace = work / "cpu.log"

    def observe(self, request, monitor, read, log, symbols, deadline, sample):
        pid1 = self.dyld is not None
        while time.monotonic() < deadline:
            status = request("query-status")
            if status["status"] == "shutdown" or read("_debugger_panic_str", 8):
                raise RuntimeError("kernel panic or shutdown before milestone")
            if not pid1 and not status["running"]:
                break
            if pid1 and self.trace.exists():
                if self.trace.stat().st_size > MAX_TRACE:
                    raise ValueError("QEMU trace limit exceeded")
                count, sites = round_trips(self.trace.read_bytes(), self.dyld)
                if sites >= 2 and count >= 8:
                    # Allow the console and timer dispatch to finish. No guest writes.
                    time.sleep(0.5)
                    request("stop")
                    break
            time.sleep(0.1)
        else:
            raise TimeoutError("no signed user transition" if pid1 else "no init bootstrap")
        regs = monitor("info registers")
        if request("query-status")["running"] or (not pid1 and
                ("EL2t" not in regs or f'PC={symbols["_load_init_program"]:x}' not in regs)):
            raise RuntimeError("wrong QEMU stop point")
        check_state(read, self.bounds, sample, pid1)
        buf = console(read, monitor)
        expected = list(NATIVE_MESSAGES)
        if pid1:
            expected += [b"loaded external trust cache module: 0", b"attempting to load /sbin/launchd", b"[1(launchd)]"]
        for message in expected:
            if message not in buf:
                raise ValueError(f"missing kernel log message {message!r}")
        ticks = read("_armcpu_timer_interrupts", 8)
        log.extend(f"\nQMP EL2t arm_vm_init returned, console=1 cpus=1 pagesize=4096 gic=1 timer_irqs={ticks}\n".encode())
        log.extend(b"QMP POST=passed pthread=1 Image4=1 CoreTrust=1 AMFI=1 CoreEntitlements=1 Sandbox=1\n")
        log.extend(b"QMP root=md0 readonly_mockfs=1 cross_page_match=1 initproc=1 panic=0\n")
        if not pid1:
            log.extend(b"QMP stopped at load_init_program before exec\n")
        else:
            count, sites = round_trips(self.trace.read_bytes(), self.dyld)
            checks = read("_cs_native4k_page_checks", 8)
            log.extend(f"QMP static_cache=1 signed_page_checks={checks} PID=1 dyld_EL0=1 "
                       f"svc_returns={count} distinct_sites={sites}\n".encode())
            if b"vm_shared_region_start_address() returned 0x1" in buf:
                log.extend(b"QMP launchd shared region not mapped, scope ends in dyld\n")
        return True
