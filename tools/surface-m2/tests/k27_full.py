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


def observe(sock, log, symbols, deadline):
    # Use the actual relocation from DarwinBoot, not an assumed physical base.
    mapping = re.search(rb"DARWINBOOT: ARM64 va=(0x[0-9a-f]+) pa=(0x[0-9a-f]+) args=(0x[0-9a-f]+)", log, re.I)
    if not mapping:
        raise ValueError("missing DarwinBoot relocation")
    va, pa, args = (int(field, 16) for field in mapping.groups())
    stage = pa + symbols["_surface_m2_stage"] - va
    if stage % 4 or not pa <= stage <= args - 4:
        raise ValueError("stage marker outside the loaded kernel")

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

            if "QMP" not in json.loads(stream.readline()):
                raise ValueError("missing QMP greeting")
            request("qmp_capabilities")
            last = None
            while time.monotonic() < deadline:
                line = monitor(f"xp /1wx {stage:#x}")
                value = int(line.split(":")[1].strip(), 16)
                if value != last:
                    log.extend(f"\nQMP surface_m2_stage={value} at {stage:#x}\n".encode())
                    last = value
                if value == 3:
                    regs = monitor("info registers")
                    pc = re.search(r"PC=([0-9a-f]+)", regs, re.I)
                    if pc and "EL2t" in regs and va <= int(pc[1], 16) < va + args - pa:
                        log.extend(f"QMP EL2t PC={pc[1]} arm_vm_init returned (early VM only)\n".encode())
                        return True
                time.sleep(0.05)
    return False
