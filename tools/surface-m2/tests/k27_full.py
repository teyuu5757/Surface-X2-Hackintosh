# SPDX-License-Identifier: MIT
"""Observe the unmodified linked kernel in TCG through a private QMP socket."""
import json
import re
import socket
import struct
import time

from build_x1e_adt import adt_node, u64
from verify_stage1 import parse_adt


def virt_adt(data):
    """Replace only the GIC geometry in a previously verified, temporary ADT."""
    root = parse_adt(data)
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


def provider_state(read, goal):
    """Read only milestone counters and presence flags. Never read PRNG state."""
    if goal not in ("crypto", "timer", "pthread", "root-search"):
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
    if goal in ("pthread", "root-search"):
        # EARLY_BOOT publishes both callback tables. BSD's pthread_init then
        # allocates the global hash table and a synchronization cleanup call.
        registered = (read("_source_pthread_status") == 0 and bool(read("_pthread_functions", 8))
                      and bool(read("_surface_pt_pthread_kern", 8)))
        initialized = bool(read("_pth_glob_hashtbl", 8)) and bool(read("_psynch_thcall", 8))
        ok = ok and registered and initialized
        report += f" pthread_registered={int(registered)} pthread_initialized={int(initialized)}"
    if goal == "root-search":
        # The function-local static counts entries after the IOBSD wait.
        attempts = read("__ZZ13IOFindBSDRootE13mountAttempts")
        vnode = bool(read("_rootvnode", 8))
        ok = ok and attempts > 0
        report += f" root_searches={attempts} root_vnode={int(vnode)}"
    return ok, report


def observe(sock, log, symbols, deadline, goal="full"):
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
            last = None
            while time.monotonic() < deadline:
                value = read("_surface_m2_stage")
                ok, detail = True, ""
                if value == 3 and goal != "full":
                    ok, detail = provider_state(read, goal)
                state = f"QMP surface_m2_stage={value} {detail}".rstrip()
                if state != last:
                    log.extend(f"\n{state}\n".encode())
                    last = state
                if value == 3 and ok:
                    regs = monitor("info registers")
                    pc = re.search(r"PC=([0-9a-f]+)", regs, re.I)
                    if pc and "EL2t" in regs and va <= int(pc[1], 16) < va + args - pa:
                        log.extend(f"QMP EL2t PC={pc[1]} arm_vm_init returned, scope={goal}\n".encode())
                        return True
                if goal != "full" and request("query-status")["status"] == "shutdown":
                    break
                time.sleep(0.05)
    return False
