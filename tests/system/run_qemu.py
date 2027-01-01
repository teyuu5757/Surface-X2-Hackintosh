#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Use a real emulated PCI xHCI, USB mass storage and HID devices in TCG."""
import argparse
import os
from pathlib import Path
import re
import select
import shutil
import socket
import subprocess as sp
import sys
import tempfile
import time
from fixture import make_disk, restore_capture

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(Path(__file__).resolve().parents[2] / folder) for folder in ("installer", "kernel", "userspace", "platform/smp")]
import package as pkg
from board import WORK
sys.path.insert(0,str(ROOT/"tests/kernel"))
from k27_full import observe, stop_before_userspace
from kc_guest import console

BASE = WORK/"virt"
LOGS = BASE/"logs"
CASES = ("usb","corrupt","no-disk","no-mouse","no-keyboard","other-input","first-only",
         "no-controller","wrong-kc","wrong-tree","wrong-ramdisk","wrong-module")


def values(registers):
    return {name:int(value,16) for name,value in re.findall(r"\b(PC|X0[0-6])=([0-9A-Fa-f]+)\b",registers)}


def result(regs,pc,case):
    rows = [values(m) for m in regs if "EL0t" in m and values(m).get("PC")==pc]
    if len(rows)!=1:
        raise ValueError("expected one PID 1 result")
    r=rows[0]
    ok,stage,disks,data,kb,mouse,irq = (r[f"X0{i}"] for i in range(7))
    if case=="no-controller":
        return not ok and stage==1 and not any((disks,data,kb,mouse,irq))
    # 1 = native event service, 3 = first action, 7 = both actions in order.
    expected = {"no-mouse": (7, 0), "no-keyboard": (0, 7),
                "other-input": (1, 1), "first-only": (3, 3)}.get(case, (7, 7))
    return (ok==int(case=="usb") and stage==5 and disks==int(case!="no-disk") and
            data==int(case not in ("no-disk","corrupt")) and (kb, mouse)==expected and irq>0)


def input_events(case, first):
    if case == "no-controller":
        return []
    events = []
    if case != "no-keyboard" and (first or case != "first-only"):
        key = {"type":"qcode", "data":"f11" if case == "other-input" else "f12"}
        events.append({"type":"key", "data":{"down":first, "key":key}})
    if case != "no-mouse":
        dx = 7 if first or case == "first-only" else -5
        if case == "other-input":
            dx = 2 if first else -2
        events.append({"type":"rel", "data":{"axis":"x","value":dx}})
    return events


class Check:
    def __init__(self,pc,case):
        self.pc,self.case=pc,case

    def observe(self,request,monitor,read,log,symbols,deadline,sample):
        next_event = time.monotonic()
        first = True
        while request("query-status")["running"] and time.monotonic()<deadline:
            if read("_debugger_panic_str",8): break
            if time.monotonic()>=next_event:
                events = input_events(self.case, first)
                if events:
                    request("input-send-event", events=events)
                first = not first
                next_event=time.monotonic()+0.5
            time.sleep(0.1)
        stopped=request("query-status")["status"]=="debug"
        if not stopped: request("stop")
        request("screendump",filename=str(LOGS/(self.case+".ppm")))
        regs=[request("human-monitor-command",**{"command-line":"info registers","cpu-index":i}) for i in range(12)]
        for m in regs:
            if values(m).get("PC")==self.pc: log.extend(("\nEL0 "+str(values(m))).encode())
        try:
            lines = console(read,monitor).splitlines()
            for line in lines:
                if any(v in line for v in (b"Surface M5",b"AppleUSB",b"panic(",b"AppleSCSI",b"M4-f",b"SurfaceHost")):
                    log.extend(b"\n"+line[:210])
        except (ValueError,RuntimeError):
            log.extend(b"\nNo kernel log available")
        return (stopped and read("_surface_m4_result")==3145740 and
                read("_surface_m2_root_stage")==4 and read("_surface_m2_root_sample",8)==sample and
                read("_processor_avail_count")==12 and read("_cs_validate_page_bad_hash",8)==0 and
                result(regs,self.pc,self.case))


def command(cfg,esp,disk,qmp,case,*,boot_disk=False):
    if any("," in str(p) for p in (disk,esp,qmp)):
        raise ValueError("comma in QEMU argument")
    cmd=[cfg.qemu,"-M","virt,gic-version=4,virtualization=on,highmem-ecam=off,highmem-mmio=off",
         "-cpu","max,cntfrq=19200000","-smp","12","-accel","tcg","-m","16384",
         "-L",cfg.firmware.parent,"-bios",cfg.firmware,"-nodefaults","-no-reboot","-no-shutdown",
         "-display","none","-serial","stdio","-monitor","none","-nic","none","-device","ramfb"]
    if not boot_disk:
        cmd+=["-drive",f"if=none,id=boot,format=raw,readonly=on,file=fat:ro:{esp}",
              "-device","virtio-blk-pci,addr=1,drive=boot,bootindex=1"]
    cmd+=["-qmp",f"unix:{qmp},server=on,wait=off"]
    if case!="no-controller":
        cmd+=["-device","qemu-xhci,id=usb,addr=2"]
        if case!="no-keyboard": cmd+=["-device","usb-kbd,bus=usb.0"]
        if case!="no-mouse": cmd+=["-device","usb-mouse,bus=usb.0"]
        if case!="no-disk":
            cmd+=["-drive",f"if=none,id=data,format=raw,readonly=on,file={disk}",
                  "-device","usb-storage,bus=usb.0,drive=data"+(",bootindex=1" if boot_disk else "")]
    return cmd


def run(cfg,case,pc,symbols,sample):
    log=bytearray()
    reject=case.startswith("wrong-")
    deadline=time.monotonic()+cfg.timeout
    with tempfile.TemporaryDirectory() as tmp:
        root=Path(tmp)
        esp=root/"esp"
        shutil.copytree(BASE/"diagnostic",esp)
        if reject:
            name={"wrong-kc":"m5.kc","wrong-tree":"m5.kc.adt","wrong-ramdisk":"m5.img",
                  "wrong-module":"m5.kc.trustcache"}[case]
            f=esp/pkg.MENU/name
            with f.open("r+b") as h:
                h.seek(-1,2)
                v=h.read(1)[0]
                h.seek(-1,2)
                h.write(bytes([v^1]))
        disk=root/"usb.raw"
        if cfg.t5_backup and case=="usb":
            restore_capture(disk,cfg.t5_backup)
            # First replay the Surface register observations and each
            # transfer. Then pass the same disk, read-only, to XNU in TCG.
            replay=root/"replay"
            sp.run(["clang++","-std=c++17","-Wall","-Wextra","-Werror",
                    "-fsanitize=address,undefined","-fno-sanitize-recover=all",
                    ROOT/"tests/usb/dma.cpp","-o",replay],check=True)
            sp.run([replay,disk],check=True)
        else:
            data=bytearray((esp/"M5CHECK.BIN").read_bytes())
            if case=="corrupt": data[-1]^=1
            make_disk(disk,data)
        qmp,dbg=root/"qmp",root/"dbg"
        cmd=command(cfg,esp,disk,qmp,case)
        if not reject: cmd+=["-S","-gdb",f"unix:{dbg},server=on,wait=off"]
        with sp.Popen(cmd,stdin=sp.PIPE,stdout=sp.PIPE,stderr=sp.STDOUT) as p, socket.socket(socket.AF_UNIX) as client:
            try:
                if not reject: stop_before_userspace(client,dbg,pc,p,deadline)
                sent=False
                while time.monotonic()<deadline:
                    if not select.select([p.stdout],[],[],0.5)[0]: continue
                    v=os.read(p.stdout.fileno(),65536)
                    if not v: break
                    log.extend(v)
                    if not sent and b"menu: shown 1 entries" in log:
                        p.stdin.write(b"1");p.stdin.flush()
                        sent=True
                    if b"before EBS EL2" in log or b"firmware retained" in log: break
                if b"boot: entry 'm5'" not in log or b"default 0 'm5'" not in log:
                    raise ValueError("unexpected boot entry")
                if reject:
                    if b"firmware retained" not in log or b"before EBS" in log:
                        raise ValueError("bad media was not refused")
                elif (b"SURFACE-M5 before EBS EL2" not in log or b"SURFACE-M5 read-only md0" not in log or
                      not observe(qmp,log,symbols,deadline,sample=sample,kc_test=Check(pc,case))):
                    raise ValueError("incorrect M5 diagnostic result")
            finally:
                p.terminate()
                try: p.wait(5)
                except sp.TimeoutExpired:
                    p.kill()
                    p.wait()
                (LOGS/(case+".log")).write_bytes(re.sub(rb"\033\[[0-9;=?]*[a-zA-Z]",b"",log).replace(b"\r",b""))
    print("PASS",case,flush=True)


if __name__=="__main__":
    ap=argparse.ArgumentParser()
    ap.add_argument("firmware",type=Path)
    ap.add_argument("--qemu",default="qemu-system-aarch64")
    ap.add_argument("--case",choices=CASES,action="append")
    ap.add_argument("--t5-backup",type=Path,help="Replay a local GPT/ESP .zip with its .hash in the usb case")
    ap.add_argument("--timeout",type=int,default=130)
    cfg=ap.parse_args()
    if cfg.t5_backup and cfg.case and "usb" not in cfg.case:
        ap.error("--t5-backup requires the usb case")
    os.umask(0o077)
    LOGS.mkdir(exist_ok=True)
    files,sample,symbols=pkg.sources(BASE,2)
    pkg.verify(BASE/"diagnostic",files,2)
    table=sp.check_output(["xcrun","nm",BASE/"launchd"],text=True)
    pc=int(re.search(r"^([a-f0-9]+) . _finish$",table,re.M)[1],16)
    for item in cfg.case or CASES: run(cfg,item,pc,symbols,sample)
