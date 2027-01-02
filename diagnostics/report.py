#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Read numeric Surface M6 tablet and power records. Keep boots separate and omit raw identifiers."""
import argparse
import json
import os
from pathlib import Path
import re
import stat
import subprocess


STAGES = ("acpi", "mapping", "clocks", "qup", "uart", "busy", "pinmux", "baud", "rx", "running")
ERRORS = ("ok", "tx", "no-response", "nak", "length", "version", "battery-absent",
          "info", "adapter", "capacity", "state", "power-changed", "rx")
PANEL = ("no-panel", "clock-map", "clock-off", "aux-map", "aux-busy", "caps", "mode", "width",
         "level", "no-publisher", "readback-failed", "published")
TOUCH = ("not-started", "map", "pins-or-power", "clocks", "controller", "bus", "descriptor", "layout",
         "pointer", "running", "transport-failed")
WIFI = ("not-powered-or-unknown", "clock-map", "power-domain", "clocks", "root-port", "link",
        "config-window", "endpoint", "endpoint-verified")
BT = ("not-attempted", "tx-failed", "timeout", "rx-failed", "invalid-reply", "version-reply")
QCA = BT[:5] + ("ok", "rejected")
SENSOR = ("not-eligible", "smem-map", "directory", "partition", "header", "items", "read")
MOTION = ("not-started", "matching", "no-accelerometer", "layout", "buffer", "read-error", "sampling")
FINGER = ("ok", "length", "truncated", "stack", "collection", "report-id", "field-count",
          "mixed-report", "no-finger", "no-tip", "axes", "report-length")
EDL = ("none", "framing", "event-limit", "rejected", "no-credit", "length", "subcommand", "rom", "empty-id")
BOARD = ("GPU0", "I2C9", "ITCH", "UR15", "BTH0", "PCI4", "SEN2", "SEN3")
FIELDS = {
    "revision": "build",
    "display": "snapshot",
    "handover": "policy attempts mask usec",
    "binding": "gate state guards passes streams reason phase role refusal dirty tagged",
    "aliases": "detail l1 l2 span offset rounded shared unique duplicates peer first low width cloned moved",
    "cmdq": "sampled producer consumer cerror gerror",
    "capture": "token efi fat fatus mirror kernel usec saved writeus atos",
    "stage2": "method error direct tg sl t0 ps caps oas first",
    "walk": "level s2ap af attr passes okmib tables tried hits bestpages holes denials",
    "ranges": "sealed early final divided probes nc readonly blocked",
    "access": "role write kind rights pieces rootcheck queuecheck rootkind rootrights queuekind queuerights",
    "reserve": "state attempts order error stride descriptors runs attrs candidates protected checked nonwb dropped",
    "transfer": "segments outside kib vector peak failures",
    "startup": "seen failed rc ee dev powerstate elapsed refused repaired",
    "download": "polls resets initial final firstkib chunks bhi bhie booterr",
    "preflight": "syncs blocks moved cerror gerror",
    "delivery": "mode contexts reread txmatch debugmatch detail priorpci newpci evtalias",
    "forwarding": "efiroot oldroot newroot action restored msiroot txroot txcard",
    "milestones": "sampled firstat urat added predb reply msiseen msitest aspm",
    "aer": "available rootat cardat rootunc cardunc rootcor cardcor roothead cardhead",
    "traffic": "rootvalid cardvalid rootreads cardreads rootdata carddata rootempty cardempty",
    "eventq": "quality exponent changed matched foundat evtype detailbits area",
    "boarddata": "subsystem chipid boardid events picked failure result",
    "domain": "handoff rejected leaves contexts reassigned verified",
    "btair": "general cancel mode filters active policy visible named hid requests completed cmderr",
    "btclassic": "length limit strongest reachable lehost announced",
    "btsecurity": "outgoing incoming requests responses rejected security smperr pinreq confirms declined",
    "smmu": "step fmt width split span qlog prior flags syncs undo blocks cause fresh live model",
    "btscan": "inquiries completed classic legacy extended connectable replies names converted bad adjusted masks vendor scanerr",
    "btpair": "starts links prompts replies auth ssp secure disconnected failed last reason",
    "tablet": "board pci fabric",
    "platform": "found held",
    "held": "dropped",
    "timeline": "now platform display usb sam battery radio bluetooth touch data wifi firmware network lit gpu gpuready scanout metal",
    "logcost": "console disk",
    "backlight": "ready nits slider iomfb swaps applied unchanged errors edge",
    "finger": "why item forms parsed tipbits expected lastid length rejected",
    "hid": "countat countbits polls wrong oversized",
    "btspeed": "now found answer reset changed refused resets lost garbage tx rx",
    "btflow": "wakes deaf stuck longest air quiet",
    "btwake": "phase rang missed empty rounds code config",
    "btos": "queries granted listening scripts ok failed restarted refused",
    "wlan": "window aperture stage fault files gate sidbits mmu mhi",
    "wifiuc": "opened selected dispatched fallback rejected lasterror",
    "wifilist": "records lists longest empty skipped requests faults lastfault updates done",
    "wifijoin": "joins accepted linked lost outcome eventerror",
    "radiobeat": "stuck",
    "radiojoined": "result at",
    "radiolost": "reason rests heard sent at",
    "radiowatch": "act silent out rests woken cured left cycled at",
    "radiosleep": "sleeps was offms late onms joinms linkms datams by again cycled at",
    "radiostall": "ms asleep at",
    "wifiway": "up posts error join link mac",
    "wifiair": "scans channels air longest wait waitmost country spared",
    "wificountry": "learnt told agree networks error later",
    "rate": "state why hz start milli back underrun tries at",
    "ratelink": "total begin active route latch atline",
    "still": "result ready off milli cut back sinkbefore sinklong times ms",
    "panelrest": "wanted now fine broken failed why step times ms slowest trained sink asks rate lanes pattern rounds forgot",
    "ninety": "why offered fine limit milli times seconds",
    "follow": "result ready on line two half three atonce plain cut back sink",
    "followuse": "one two half three four slowms cuts cutmost odd late halves rebased changes lead inone intwo inthree infour",
    "vary": "asked unread dprev ports spread psr psrcaps psron replay avrcontrol avrmode avrtrigger avrtotal takeover",
    "cpu": "state step why scmi offers bin waited at",
    "cpudomain": "n why offers sustained top count left",
    "cpulimits": "n highest lowest start",
    "cpuraised": "n why status was now",
    "cputrial": "n place want back slow fast why",
    "cpufast": "n why status count w0 w1 w2 w3 w4 w5 w6 w7 w8 w9",
    "cpuaccount": "core rest wall",
    "cpuruns": "first second nofast why again",
    "cpucache": "why size state",
    "cpucachewake": "why size state lost",
    "cpumode": "at now rests first second fails",
    "cpumoves": "t0 p0 t1 p1 t2 p2 t3 p3 t4 p4 t5 p5 t6 p6 t7 p7",
    "disk": "found segment rid id klass cmd portid portcmd buses",
    "diskway": "route gdsc cfg clocks votes lnk portid portcmd cmd pm signals",
    "diskregs": "caplo caphi version cc csts",
    "diskmap": "why old branches phase syncs cause events kind flags ours",
    "diskid": "m0 m1 m2 m3 m4 m5 m6 m7 m8 m9 f0 f1 spaces sectors bytes",
    "disktable": "header list places used",
    "diskpart": "n type first sectors",
    "diskend": "why place answers answer slowest stopped holds ms at",
    "diskown": "why parts root",
    "disklent": "wish least piece given on why answer us at",
    "diskhealth": "why answer at",
    "disklink": "rests why",
    "chargelimit": "state ways way former percent asked wish wishflags may kept sent off error status at",
    "chargeraw": "size rawone rawtwo rawthree rawfour at",
    "disksubstates": "portcan portone porttwo diskcan diskone disktwo ltr",
    "diskrest": "on why answer alone kinds enter leave deepenter deepleave",
    "diskstate": "n rest enter leave most idle active",
    "disklook": "why answer",
    "diskio": "reads kib writes wrote flushes errors refused again slowest lanes deepest handed why at frees freed kept",
    "powerbus": "why arbiter count pages us",
    "powerpage": "page why status",
    "powerpin": "why kind state mode0 mode1",
    "poweroff": "why regions pages watch",
    "samstate": "awake",
    "clock": "state why sam calendar up",
    "fan": "n at rpm why reported given orders",
    "cover": "state there given arrivals error why at keyid keybytes country padid padbytes keyreports keylong padreports padlong refused events other rxerr",
    "buttons": "why powerkind leftkind leftmode rightkind rightmode powerbits leftbits rightbits left right power given sleeps lights sent refused missed",
    "buttonpins": "pinpage n states",
    "buttonsearch": "inputs leftover pull",
    "buttonmoves": "pinpage level at changes",
    "powerdata": "page at w0 w1 w2 w3 w4 w5 w6 w7",
    "cpugov": "n at sets fails slowest frames drain supply steps percent quick doubts sures programs",
    "memclock": "n cache memory sets fails",
    "unused": "there ran off stuck",
    "memswitch": "fits cache memory unit0 width0 unit1 width1",
    "cpufeatures": "midr pfr0 pfr1 zfr0 smfr0 isar0 isar1 isar2 mmfr0 mmfr1 mmfr2",
    "cputime": "n cluster mean together now allowed decic low middle high most",
    "cpulevels": "n from a0 a1 a2 a3 a4 a5 a6 a7 k0 k1 k2 k3 k4 k5 k6 k7",
    "cpuplace": "timer p0 p1 p2 p3 p4 p5 p6 p7 p8 p9 p10 p11",
    "cpuclock": "round at set0 set1 c0 c1 c2 c3 c4 c5 c6 c7 c8 c9 c10 c11",
    "network": "driver code scans bss connection auth attached server",
    "wcn": "boot current",
    "bridge": "route bases id klass header buses cap ltssm reason slot",
    "receive": "identity step result adverts stopped reset",
    "transport": "state node opened opens writes reads outbound inbound events drops errors",
    "sources": "devices sensors builtin missing invalid kind",
    "queues": "valid desc txlen rxlen txpending rxpending",
    "pcie": "cfgstatus confirm enabled config msi vectors bar",
    "edl": "event length code subcode why credit frames ibs",
    "hci": "features le buffers mtu packets",
    "motion": "stage scans found samples flat errors turns direction target rc",
    "directory": "cache cached",
    "dpcd": "depth bytes",
    "layout": "report tip xpos xbits xmax ypos ybits ymax timeouts skips resets unknown ignored",
    "sensor": "stage items",
    "qca": "ver bidresult rom patch bid",
    "panel": "stage clocks caps mode level maximum writes intr",
    "screen": "given shown refused outs faults strange",
    "touchpower": "known before raised",
    "touchrate": "most quick slow late repairs",
    "touchedge": "docks late",
    "touchwake": "phase rang missed empty rounds code config",
    "touchkinds": "screens pens trackpads digitizers others places unsure",
    "touch": "stage clocks fw cfg scl pads gpio result state failure dlen maxin reports errors nacks",
    "input": "contacts lifts sent refused lost zones turns target applied",
    "temp": "scan mask channel raw decic error",
    "tempname": "channel error n0 n1 n2 n3 n4",
    "charger": "n at ac adapter step after state pct ma",
    "empty": "at pct limit begun",
    "radio": "known levels",
    "wifi": "stage gdsc clocks lnk mapped match cmd pm",
    "bt": "stage wrap fw busy pins div cfg dfs tx rx result hci status txerr rxerr",
    "uart": "raw subr effective source proof reject flags parity lines rxsize txsize rev type general index",
    "probe": "acpi stage wrap fw busy pins txfifo rxfifo div cfg dfs",
    "link": "version error cid len tx rx ack nak hcrc pcrc other mismatch timeout retry size txerr rxerr",
    "power": "n ac state pct rem full unit rate mv validma ma changes history published",
}
HEX = set(("token attrs sink asks forgot cmderr last scanerr window fault files mmu mhi boot bases id klass buses cap forms cfgstatus confirm enabled config msi bar event code subcode rc cached "
           "items rom patch bid before raised board pci fabric clocks caps mode intr scl pads gpio zones mask known levels gdsc lnk cmd "
           "acpi wrap fw busy pins cfg dfs version txerr rxerr proof reject flags lines general rid portid portcmd votes caplo caphi cc csts "
           "m0 m1 m2 m3 m4 m5 m6 m7 m8 m9 f0 f1 awake orders powerkind leftkind leftmode rightkind rightmode powerbits leftbits rightbits pinpage states sinkbefore sinklong sink "
           "unread dprev ports spread psr psrcaps psron replay avrcontrol avrmode avrtrigger avrtotal takeover n0 n1 n2 n3 n4 keyid padid portcan portone porttwo diskcan diskone disktwo ltr rawone rawtwo rawthree rawfour").split())
RAM_REASONS = ("none", "outside-ram", "kernel-overlap", "pool-overlap", "outside-efi-ranges",
               "descriptor-unavailable", "mapping-failed", "final-map-gap", "ineligible-final-type",
               "efi-owner-changed", "read-protected", "permission-unknown", "write-to-read-only",
               "cache-policy-change")
PROOF = {1: "SBUF", 2: "BAUD-field", 4: "SUBR-4M", 8: "_INI", 16: "_CRS"}
REJECT = {1: "rate", 2: "format", 4: "parity", 8: "flow", 16: "multiple-routes", 32: "handoff"}
FLAGS = {1: "MSHW0084", 2: "UR23-route", 4: "4M-8N1", 8: "UART-window", 64: "DSDT", 128: "UR23"}
COMMANDS = {19: "version", 1: "presence", 2: "pack", 3: "status", 13: "adapter"}


# drivers/display/PanelRate.h
RATE = ("not-started", "waits-for-volume", "stays", "changing", "changed", "taken-back", "confirmed")
RATE_WHY = ("fine", "asked-for-60", "earlier-start-unconfirmed", "no-note", "no-map", "interface-off", "other-timing",
            "early-fetch", "other-route", "other-link", "other-blank", "busy", "no-edge", "not-latched",
            "read-back", "underrun", "wrong-rate", "too-late", "publish")
# drivers/cpu/SurfaceCPU.cpp and Scmi.h
CPU_STATE = ("waits", "no-volume", "skipped", "read", "clocks-measured", "stopped", "governs", "off")
SCMI = ("fine", "busy", "silent", "broken", "short", "odd", "denied", *[None]*9,
        "bad-table", "wrong-clock", "highest-below-middle", "bad-idle-account", "core-silent", "cores-elsewhere", "not-set")
# platform/PowerLog.h and diagnostics/SurfaceJournal.cpp
POWER_WHY = ("read", "another-arbiter", "no-peripherals", None, None, None, *[None]*10, "last-start-ended-here", "no-note", "no-map")
# platform/sam/Sam.h, Error and Fan
SAM_WHY = ("fine", "not-sent", "no-answer", "refused", "bad-size", "bad-version", "absent", "bad-info", "bad-adapter", "bad-capacity", "bad-state", "unstable", "not-received")
# drivers/battery/Charge.h
CHARGER_STEP = ("seen", "charging", "not-charging")
CLOCK_STATE = ("not-asked", "set", "kept", "no-answer", "implausible")
FAN_PROFILE = ("none", "quiet", "balanced", "better", "best")
# drivers/display/PanelStill.h
STILL_WHY = ("proven", "switched-off", "panel-does-not-follow", "busy", "panel-refused", "not-taken-over", "registers-refused", "not-longer", "does-not-end", "signal-lost", "underrun", "old-rate-lost")
# drivers/display/FollowProof.h
FOLLOW_WHY = ("proven", "never-switched-on", "no-long-refresh", "busy", "lines-stand", "not-taken-over", "registers-refused", "wrong-length", "first-step-too-long", "does-not-end",
              "signal-lost", "underrun", "old-rate-lost", "other-lengths-than-planned", "the-last-try-did-not-come-back", "no-word-on-the-disk")
# platform/PmicRead.h and drivers/buttons/SurfaceButtons.cpp
BUTTONS_WHY = ("read", "another-arbiter", "no-peripherals", "bus-busy", "bus-refused", "no-channel", *[None]*10, "no-map", "not-as-expected", "no-device")
SUPPLY = ("external", "battery", "nearly-empty")
# platform/SurfaceOff.cpp
OFF_WHY = ("by the firmware", "no word from the loader", "no mapping", "the loader's record is not whole", "the kernel's memory attributes differ", "no way before it")
# drivers/storage/NvmeDisk.h (Why, kind) and SurfaceNVMe.cpp
DISK_WHY = ("read", "firmware-knows-none", "on-another-segment", "no-note", "no-mapping", "port-has-no-power-or-clock", "port-not-as-expected",
            "no-link", "another-device", "disk-asleep", "address-not-as-expected", "controller-not-as-expected", "access-still-under-way",
            "smmu-queue-busy", "no-table-of-its-own", "no-buffer", "controller-stuck", "command-failed", "no-answer", "answer-to-another-command", "command-not-allowed",
            "sectors-not-as-expected", "no-partition-table", "bad-partition-table",
            "no-loader-map", "no-volume", "note-unreadable", "last-start-ended-here", "not-shown-to-the-system")
DISK_PLACE = ("clocks", "port", "registers", "table", "controller-off", "memory-allowed", "controller-on", "identify-controller", "identify-namespace",
              "queues", "partitions", "done")
# drivers/storage/NvmeStream.h
DISK_TABLE = ("made", "smmu-not-as-expected", "directory-not-as-expected", "unreadable", "entry-not-as-expected", "alignment",
              "no-tag", "not-writable", "command-failed", "not-as-written")
DISK_TYPE = ("other", "efi-system", "microsoft-reserved", "windows-data", "windows-recovery", "linux", "apfs", "apple-isc", "apple-recovery", "surface-x2-start")
DISK_OWN = ("ours", "none-of-ours", "one-missing-or-twice", "another-partition-over-them", "not-as-made")
PCI_POINTS = ("unknown", "armed", "before-reset", "after-reset", "msi-on", "rom-stable",
              "before-doorbell", "submitted", "reply", "ready-mmio", "cleanup")
AREAS = ("unknown", "first-page", "first-segment-tail", "msi-page", "other")
BOARD_POINTS = ("pending", "target", "exact", "default", "reference-3378", "missing",
                "regulatory", "upload", "rfkill-quirk", "legacy")


def hexa(tag, name):
    """Whether a line has this number in hex: everywhere the same, but for the line on the system cache."""
    return name in ("size", "state") if tag in ("cpucache", "cpucachewake") else name in HEX


def decode(message):
    match = re.search(r"\bSurface M61 (loaded|worker failed|" + "|".join(FIELDS) + r")\b(.*)$", message.strip())
    if not match:
        return None
    tag, payload = match.groups()
    row = {}
    keys, items = FIELDS.get(tag, "").split(), payload.split()
    if tag == "timeline" and len(items) == len(keys)-1:
        keys.remove("scanout")      # rc28
    if tag == "poweroff" and len(items) == len(keys)-1:
        keys.remove("watch")        # up to 27.3-0.5.5
    if tag == "cputime" and len(items) == len(keys)-1:
        keys.remove("together")     # up to 27.3-0.9.7
    if tag == "cpuruns" and len(items) == len(keys)-1:
        keys.remove("again")        # up to 27.3-1.1.4
    if tag == "cpugov" and len(items) < len(keys):
        keys = keys[:-3] if len(items) == len(keys)-3 else keys[:-4]        # DOUBTS, SURES and PROGRAMS since 27.3-1.1.8, QUICK since 27.3-0.10.16
    if tag == "buttons" and len(items) == len(keys)-1:
        keys.remove("lights")       # up to 27.3-0.9.39
    if tag == "buttons" and len(items) == len(keys)-2:
        keys = [k for k in keys if k not in ("sleeps", "lights")]       # up to 27.3-0.9.36
    if tag == "diskio" and "frees=" not in payload:
        keys = keys[:-3]            # up to 27.3-0.8.0
    if tag == "diskio" and len(items) in (len(keys) - 1, len(keys) - 3):
        # Up to 27.3-0.2.6 without helpers, up to 27.3-0.2.4 with one command at a time.
        keys = [k for k in keys if k not in (("handed",) if len(items) == len(keys) - 1 else ("lanes", "deepest", "handed"))]
    if len(keys) != len(items):
        return None
    try:
        for key, item in zip(keys, items):
            name, value = item.split("=", 1)
            wide = name == "states" or tag == "cpufeatures"    # two digits for each pin of a chip; whole registers
            if name != key or not re.fullmatch(r"-?[0-9a-fA-F]{1,%d}" % (36 if wide else 10), value):
                return None
            number = int(value, 16 if hexa(tag, name) or tag == "cpufeatures" else 10)
            if not (-(1 << 31) if name in ("ma", "decic") else 0) <= number <= (1 << 144 if wide else 0xffffffff):
                return None
            row[name] = number
    except ValueError:
        return None
    if tag == "tablet":
        pci = row["pci"]
        if (row["fabric"] > 255 or row["board"] & ~0x0101ffff or pci & ~0x7fffff07 or
                (pci & 255) > 4 or (pci > 255 and (pci & 255) != 4) or
                (pci > 4095 and not pci & 2048)):
            return None
        row["resources"] = [k for i, k in enumerate(BOARD) if row["board"] & (257 << i) == (1 << i)]
        row["conflicts"] = [k for i, k in enumerate(BOARD) if row["board"] & (256 << i)]
        row["pcie_routes"] = [label for mask, label in ((3, "SMMU"), (7, "ITS"), (24, "ECAM"))
                              if row["fabric"] & mask == mask]
        row["power_sequence"] = row["board"] & 0x01010000 == 0x10000
        row["efi_endpoint"] = (row["pci"] & 255) == 4
        if pci & 2048:
            row["efi_device"] = dict(bar=bool(pci & 4096), pm=(pci >> 14) & 3 if pci & 8192 else None,
                                     msi_vectors=1 << ((pci >> 17) & 7) if pci & 65536 else 0,
                                     msi64=bool(pci & 0x100000), speed=(pci >> 21) & 15, lanes=pci >> 25)
        row["smem_reserved"] = bool(row["fabric"] & 32)
    elif tag == "backlight":
        if row["ready"] > 1:
            return None
        row["requests"] = sum(row[k] for k in ("nits", "slider", "iomfb", "swaps"))
    elif tag == "finger":
        if (row["why"] >= len(FINGER) or row["item"] >= 4096 or row["forms"] & 255 > 31 or row["forms"] >> 8 > 10 or
                row["parsed"] >= 4096 or row["tipbits"] > 16 or row["lastid"] > 255 or
                max(row["expected"], row["length"]) > 65534):
            return None
        row["reason"] = FINGER[row["why"]] if row["expected"] or row["why"] else "not-attempted"
        row["using_count"] = bool(row["forms"] & 16)
        row["fingers_per_report"] = row["forms"] >> 8     # since 27.3-0.0.8
    elif tag == "hid":
        if row["countbits"] > 16 or row["countat"] > 65533*8:
            return None
    elif tag == "revision":
        if row["build"] not in (5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22):
            return None
    elif tag == "display":
        if row["snapshot"] > 1:
            return None
    elif tag == "handover":
        if row["policy"]>4 or row["attempts"]>3 or row["mask"]>=(1<<(2*row["attempts"])):
            return None
        row["complete"]=bool(row["attempts"] and row["mask"]==(1<<(2*row["attempts"]))-1)
    elif tag == "cmdq":
        if (row["sampled"]>1 or max(row["producer"],row["consumer"])>=1<<20 or
                row["cerror"]>127 or row["gerror"]>511):
            return None
        row["idle"]=bool(row["sampled"] and row["producer"]==row["consumer"] and
                         not row["cerror"] and not row["gerror"])
    elif tag == "startup":
        points=("none","power-on","reset","boot-rom","contexts","firmware-file","first-buffer",
                "bhi-submit","bhi-reply","ready","image-vector","bhie-submit","bhie-reply","mission")
        faults=("none","window","dma-address","image-shape","image-data","offline",
                "unstable-boot-rom","pci-command","context","mapping","data-visibility","bhi-registers")
        seen,failed,rc=row["seen"],row["failed"],row["rc"]
        if (seen>=1<<(len(points)-1) or failed>=len(points) or bool(failed)!=bool(rc) or
                (failed and not (seen & (1<<(failed-1)))) or row["repaired"]>1 or
                row["refused"]>=len(faults) or row["powerstate"]>65535 or max(row["ee"],row["dev"])>255):
            return None
        row.update(first_error=points[failed],guard=faults[row["refused"]],
                   errno=rc-(1<<32) if rc&0x80000000 else rc,
                   milestones=[p for i,p in enumerate(points[1:]) if seen&(1<<i)])
    elif tag == "download":
        if (row["polls"]>101 or row["resets"]>row["polls"] or
                (row["initial"]|row["final"])&~0xffff07 or row["firstkib"] not in (0,512) or
                row["chunks"] not in (0,12) or max(row["bhi"],row["bhie"])>3):
            return None
    elif tag == "delivery":
        if (row["mode"]>3 or row["contexts"] not in (0,1,3,7) or row["reread"]>3 or
                row["txmatch"] not in (0,1,3,5,7) or row["debugmatch"] not in (0,1,3,5,7,9,17) or
                row["detail"]>524288 or max(row["priorpci"],row["newpci"])>255 or
                row["evtalias"]>2):
            return None
        row.update(addressing=("pending","reused","private-identity","private-remap")[row["mode"]],
                   event_alias=("unknown","unchanged","changed")[row["evtalias"]])
    elif tag == "forwarding":
        if (row["efiroot"]>8 or row["action"]>4 or row["restored"]>2
                or max(row[k] for k in ("oldroot","newroot","msiroot","txroot","txcard"))>7
                or (row["action"]==2 and (row["oldroot"]&4 or row["newroot"]!=row["oldroot"]|4))):
            return None
        row["path"]=("pending","already-enabled","enabled","denied","readback-failed")[row["action"]]
    elif tag == "milestones":
        points = (row["firstat"], row["urat"], row["msiseen"])
        if (row["sampled"] > 1023 or any(i and (i >= len(PCI_POINTS) or
                not row["sampled"] & (1 << (i-1))) for i in points)
                or max(row["added"], row["predb"], row["reply"]) > 255
                or row["msitest"] > 15 or row["aspm"] > 7
                or bool(row["added"]) != bool(row["firstat"])):
            return None
        row.update(first_error=PCI_POINTS[points[0]], first_ur=PCI_POINTS[points[1]],
                   first_msi=PCI_POINTS[points[2]],
                   runtime_registers=bool(row["sampled"] & 256))
    elif tag == "aer":
        if row["available"] > 15:
            return None
        for end, bit in (("root", 1), ("card", 2)):
            point, h = row[end+"at"], row[end+"head"]
            if (point >= len(PCI_POINTS) or h > 31 or (h and (not point or (h&7) not in range(1,5))) or
                    bool(point) != bool(row[end+"unc"]) or
                    (not row["available"] & bit and (point or row[end+"cor"]))):
                return None
            if h:
                row[end+"_request"] = dict(step=PCI_POINTS[point], wlan=bool(h&8),
                                           write=bool(h&16), area=AREAS[h&7])
    elif tag == "traffic":
        for end in ("root","card"):
            valid = row[end+"valid"]
            if valid>7:
                return None
            for i, field in enumerate(("reads", "data", "empty")):
                if not valid & (1<<i):
                    if row[end+field]:
                        return None
                    row[end+field]=None
    elif tag == "eventq":
        quality = ("unknown", "mapped", "cursors-only", "readable", "overflow-or-gap", "unstable")
        if (row["quality"] >= len(quality) or row["exponent"]>31 or row["matched"]>row["changed"]
                or row["foundat"]>=len(PCI_POINTS) or row["evtype"]>255 or row["detailbits"]>3
                or row["area"]>=len(AREAS) or bool(row["foundat"])!=bool(row["matched"])
                or (row["quality"]<3 and row["matched"])):
            return None
        row.update(source=quality[row["quality"]], step=PCI_POINTS[row["foundat"]],
                   region=AREAS[row["area"]])
    elif tag == "boarddata":
        picked, failure = row["picked"], row["failure"]
        if (row["events"]>511 or picked not in (0,2,3,4,5,9) or failure>=len(BOARD_POINTS)
                or bool(failure)!=bool(row["result"])
                or any(i and not row["events"]&(1<<(i-1)) for i in (picked, failure))):
            return None
        row.update(selection=BOARD_POINTS[picked], failed_at=BOARD_POINTS[failure] if failure else None,
                   rfkill_quirk=bool(row["events"]&128))
    elif tag == "preflight":
        if (row["syncs"]>3 or row["moved"]>1 or row["blocks"] not in (0,15,31,63) or
                row["cerror"]>127 or row["gerror"]>511 or
                (row["moved"] and (row["syncs"]!=3 or not row["blocks"]))):
            return None
    elif tag == "aliases":
        details=("none","invalid-span","invalid-address-bits","null-leaf","directory-overlap",
                 "queue-overlap","pool-overlap","peer-root-in-pool","directory-unreadable",
                 "leaf-unreadable","audit-limit","invalid-ste","directory-changed","stream-changed",
                 "parent-not-writable","entry-not-writable","clone-mismatch","pointer-changed",
                 "queue-not-writable","vmid-exhausted","command-failed")
        if (row["detail"]>=len(details) or row["span"]>31 or row["width"]>9 or row["l2"]>256 or
                max(row[k] for k in ("l1","peer","first","rounded","shared"))>2048 or
                row["unique"]+row["duplicates"]>2048 or max(row["low"],row["offset"])>16320 or
                (row["low"]|row["offset"])&63 or row["moved"]>row["cloned"] or row["cloned"]>1 or
                (row["rounded"] and (row["first"]>=2048 or not 0<row["low"]<32<<row["width"])) or
                (row["shared"] and row["peer"]>=2048)):
            return None
        row["result"]=details[row["detail"]]
        row["path"]="private-copy" if row["moved"] else "copy-prepared" if row["cloned"] else "original"
    elif tag == "binding":
        states=("unused","invalid-handoff","route-or-rmr","exit-mismatch","unrecognized-layout",
                "unsafe-root","control-ram","directory","alias","busy","no-free-vmid",
                "changed","readback","published","restored","restore-unconfirmed")
        if (row["state"]>=len(states) or row["reason"]>=13 or row["gate"]>4 or
                row["guards"]>127 or row["passes"]>2 or row["streams"]>32768 or row["phase"]>4 or
                row["role"]>8 or row["refusal"]>=len(RAM_REASONS) or max(row["dirty"],row["tagged"])>1):
            return None
        row["result"]=states[row["state"]]
        row["failure"]=states[row["reason"]] if row["reason"] else None
        row["private_ram"]=RAM_REASONS[row["refusal"]]
    elif tag == "capture":
        if (row["efi"]>20 or row["kernel"]>20 or row["fat"]>9 or row["mirror"]>1 or row["atos"]>2):
            return None
    elif tag == "reserve":
        states = ("not-attempted", "no-low-pages", "get-memory-map", "descriptor-layout",
                  "range-limit", "no-eligible-memory", "pool-not-covered", "ready",
                  "address-mismatch", "free-pages")
        if (row["state"] >= len(states) or row["order"]>3 or row["attrs"]>63 or
                row["nonwb"]>127 or row["descriptors"]>65535 or row["runs"]>1023 or
                row["dropped"]>1 or (row["runs"] and not row["descriptors"]) or
                max(row[k] for k in ("attempts","error","stride","candidates","protected","checked"))>255 or
                (row["state"]==7 and not (row["order"] and row["attempts"] and row["runs"] and
                                         row["stride"]>=40 and not row["error"]))):
            return None
        row.update(phase=states[row["state"]], retained_mib=(16 << row["order"]) if row["state"]==7 else 0,
                   protocol=bool(row["attrs"]&8), page_checks=bool(row["attrs"]&16),
                   page_check_passed=bool(row["attrs"]&32))
    elif tag == "transfer":
        if row["segments"]>65535 or row["outside"]>row["segments"] or row["vector"]>1:
            return None
        row["image_in_pool"]=bool(row["segments"] and row["vector"] and not row["outside"])
    elif tag == "domain":
        reasons=RAM_REASONS
        if (row["handoff"]>2 or row["rejected"]>=len(reasons) or
                max(row["leaves"],row["contexts"])>4097 or max(row["verified"],row["reassigned"])>1):
            return None
        row.update(reason=reasons[row["rejected"]])
    elif tag == "ranges":
        if (row["sealed"]>1 or row["early"]>1023 or row["final"]>768 or
                row["divided"]>8192 or row["probes"]>262144 or row["nc"]>row["probes"] or
                row["readonly"]+row["blocked"]>(1<<28) or
                (row["sealed"] and (not row["early"] or not row["final"]))):
            return None
    elif tag == "access":
        roles=("none","stream-table","command-queue","directory-slot","target-leaf",
               "target-entry","leaf-inspection","context-inspection","stage-2-table")
        if (row["role"]>=len(roles) or row["write"]>1 or row["pieces"]>1791 or
                max(row["kind"],row["rootkind"],row["queuekind"])>255 or
                any(row[k] not in (0,1,2,5,6,8,16) for k in ("rights","rootrights","queuerights")) or
                max(row["rootcheck"],row["queuecheck"])>=len(RAM_REASONS)):
            return None
        row.update(operation=roles[row["role"]], root_reason=RAM_REASONS[row["rootcheck"]],
                   queue_reason=RAM_REASONS[row["queuecheck"]])
    elif tag == "stage2":
        methods=("none","identity","translated")
        errors=("none","unsupported-capabilities","descriptor-format","stream-policy",
                "table-geometry","root-address","unsafe-table-address","table-inaccessible",
                "invalid-descriptor","unmapped","read-write-permissions","access-flag",
                "memory-type","physical-mismatch","alignment","search-limit","attributes-changed",
                "stream-changed","address-window")
        if (row["method"]>=len(methods) or max(row["error"],row["direct"])>=len(errors) or
                max(row["tg"],row["sl"],row["first"])>3 or row["t0"]>63 or
                row["ps"]>7 or row["caps"]>255 or row["oas"] not in (0,32,36,40,42,44,48,52) or
                (row["method"]==1 and row["direct"]) or (row["method"]==2 and not row["direct"])):
            return None
        row.update(selection=methods[row["method"]], reason=errors[row["error"]],
                   identity_result=errors[row["direct"]] if row["direct"] or row["method"] else "not-tried",
                   granule_kib=(4,64,16,0)[row["tg"]] if row["oas"] else 0)
    elif tag == "walk":
        if (max(row["level"],row["s2ap"])>3 or row["af"]>1 or row["attr"]>15 or
                row["passes"]>255 or row["okmib"] not in (0,30,62,126) or
                row["hits"]>row["tried"] or row["tried"]>2048 or row["tables"]>65535 or
                row["bestpages"]>32256 or row["okmib"]*256>row["bestpages"] or
                (row["okmib"] and not row["passes"])):
            return None
    elif tag == "btair":
        if row["cmderr"]>0xffffff or max(row["mode"],row["policy"])>255:
            return None
    elif tag == "btclassic":
        if max(row["length"],row["limit"])>255 or row["strongest"]>127 or row["reachable"]>3 or max(row["lehost"],row["announced"])>1:
            return None
    elif tag == "wifiair":
        if row["air"]>row["longest"] or row["wait"]>row["waitmost"]:
            return None
    elif tag == "wificountry":
        if row["learnt"]>1 or row["agree"]>row["networks"] or (row["agree"] and 2*row["agree"]<=row["networks"]):
            return None
    elif tag == "rate":
        if row["state"]>=len(RATE) or row["why"]>=len(RATE_WHY) or row["hz"] not in (60,90,120):
            return None
        row["result"], row["reason"] = RATE[row["state"]], RATE_WHY[row["why"]]
    elif tag == "ninety":
        if row["why"] >= len(RATE_WHY) or row["offered"] > 1 or row["fine"] > 1 or row["limit"] not in (0, 90):
            return None
        row["reason"] = RATE_WHY[row["why"]]
    elif tag == "cpu":
        # WHY is the first letter of the note when a start skips the probe, and a step without a volume.
        if row["state"]>=len(CPU_STATE) or row["step"]>4 or (row["state"]>2 and row["why"]>=len(SCMI)):
            return None
        row["result"] = CPU_STATE[row["state"]]
        row["reason"] = SCMI[row["why"]] if row["state"]>2 else row["why"]
        row["gpu_bin"] = None if row["bin"]==0xffffffff else row["bin"]
    elif tag == "cpudomain":
        if row["n"]>1 or row["why"]>=len(SCMI) or row["count"]>32:
            return None
        row["reason"] = SCMI[row["why"]]
    elif tag == "cputrial":
        if row["n"]>1 or row["place"]>=32 or row["slow"]>row["fast"] or row["why"]>6:
            return None
    elif tag == "cpumoves":
        # In order, and empty places only at the end.
        moves=[(row[f"t{i}"],row[f"p{i}"]) for i in range(8) if row[f"t{i}"]]
        if not moves or any(row[f"t{i}"] or row[f"p{i}"] for i in range(len(moves),8)) or moves!=sorted(moves,key=lambda m:m[0]) or any(p>=200 or p%100>=32 for _,p in moves):
            return None
        row["moves"]=[dict(at_ms=t,cluster=p//100,place=p%100) for t,p in moves]
    elif tag == "powerdata":
        if not 0x70<=row["page"]<=0x7f or row["at"]%32 or row["at"]>224:
            return None
    elif tag == "powerpage":
        if not 0x70<=row["page"]<=0x7f or row["why"] not in (3,4):
            return None
    elif tag == "powerpin":
        if row["why"]>5:
            return None
        # drivers/pinctrl/qcom/pinctrl-spmi-gpio.c: the input's level, input or output, on or off.
        row["high"]=bool(row["state"]&1)
    elif tag == "clock":
        if row["state"] >= len(CLOCK_STATE) or row["why"] >= len(SAM_WHY):
            return None
        row.update(result=CLOCK_STATE[row["state"]], reason=SAM_WHY[row["why"]], ahead=None if row["why"] else row["sam"] - row["calendar"])
    elif tag == "fan":
        orders = [row["orders"] >> 4 * i & 15 for i in range(2)]
        if row["why"] >= len(SAM_WHY) or row["given"] > 4 or row["reported"] > 255 or row["rpm"] > 65535 or max(orders) >= len(SAM_WHY) or row["orders"] >> 8:
            return None
        # The SAM numbers the profiles in its own way: 1 normal, 2 battery saver.
        row.update(reason=SAM_WHY[row["why"]], turning=bool(row["rpm"]) and not row["why"], profile=FAN_PROFILE[row["given"]],
                   sam_profile={0: "none", 1: "balanced", 2: "quiet", 3: "better", 4: "best", 255: "unknown"}.get(row["reported"], str(row["reported"])),
                   refused=[name for name, e in zip(("thermal", "fan"), orders) if e])
    elif tag == "cover":
        # platform/sam/Cover.h: the state, and which of the two the system has.
        if row["state"] > 4 or row["there"] > 1 or row["given"] > 3 or max(row["error"], row["why"]) >= len(SAM_WHY) or max(row["keybytes"], row["padbytes"]) > 2048:
            return None
        row.update(phase=("unasked", "unknown", "away", "settling", "here")[row["state"]], has=[name for i, name in enumerate(("keyboard", "touchpad")) if row["given"] >> i & 1],
                   reason=SAM_WHY[row["why"]])
    elif tag == "tempname":
        text = b"".join(row[f"n{i}"].to_bytes(4, "little") for i in range(5)).rstrip(b"\0")
        if not 1 <= row["channel"] <= 16 or row["error"] >= len(SAM_WHY) or len(text) > 18 or any(not 32 < c < 127 for c in text):
            return None
        row.update(reason=SAM_WHY[row["error"]], name=text.decode())
    elif tag == "charger":
        if not row["n"] or row["ac"] > 1 or bool(row["adapter"]) != bool(row["ac"]) or row["step"] >= len(CHARGER_STEP) or row["state"] > 15 or row["pct"] > 100:
            return None
        row["what"] = CHARGER_STEP[row["step"]] if row["ac"] else "gone"
    elif tag == "empty":
        if max(row["pct"], row["limit"]) > 100 or row["pct"] > row["limit"] or row["begun"] > 1:
            return None
    elif tag == "buttons":
        if row["why"] >= len(BUTTONS_WHY) or not BUTTONS_WHY[row["why"]] or row["given"] > 1 or row["refused"] > row["sent"]:
            return None
        def pin(side):
            kind, mode = row[side + "kind"], row[side + "mode"]
            return kind & 255 == 16 and bool(mode & 0x8000) and (mode & 3 if kind >> 8 >= 16 else mode >> 4 & 7) in (0, 2)
        row.update(reason=BUTTONS_WHY[row["why"]], power_readable=row["powerkind"] >> 8 in (8, 9), left_readable=pin("left"), right_readable=pin("right"))
    elif tag == "buttonpins":
        if not 0 < row["n"] <= 18 or row["states"] >> 8 * row["n"]:
            return None
        bytes_ = [row["states"] >> 8 * (row["n"] - 1 - i) & 255 for i in range(row["n"])]
        row["pins"] = [None if b == 255 else dict(on=bool(b & 128), way=("in", "out", "both", "analog")[b >> 5 & 3], high=bool(b & 16), pull=b & 7) for b in bytes_]
    elif tag == "still":
        if row["result"] >= len(STILL_WHY) or row["ready"] > 1 or row["off"] > 1 or row["ready"] != (not row["result"]):
            return None
        row["reason"] = STILL_WHY[row["result"]]
    elif tag == "follow":
        if row["result"] >= len(FOLLOW_WHY) or row["ready"] > 1 or row["on"] > 1 or row["ready"] != (not row["result"]):
            return None
        row["reason"] = FOLLOW_WHY[row["result"]]
    elif tag == "followuse":
        # Refreshes in a second, of all that there were while it was on; a step is 8.352 ms.
        steps = row["one"] + 2 * row["two"] + 2.5 * row["half"] + 3 * row["three"] + 4 * row["four"]
        row["hz"] = round(119.73 * (row["one"] + row["two"] + row["half"] + row["three"] + row["four"]) / steps, 1) if steps else 0
    elif tag == "poweroff":
        if row["why"]>=len(OFF_WHY):
            return None
        row["way"]=OFF_WHY[row["why"]]
    elif tag == "disk":
        if row["segment"]>255 or row["rid"]>65535:
            return None
    elif tag == "diskmap":
        if row["why"]>=len(DISK_TABLE):
            return None
        row["table"]=DISK_TABLE[row["why"]]
    elif tag == "diskown":
        if row["why"]>=len(DISK_OWN) or row["parts"]!=(0 if row["why"] else 3) or row["root"]>1:
            return None
        row["written"]=DISK_OWN[row["why"]]
    elif tag == "diskio":
        if row["why"]>=len(DISK_WHY):
            return None
        row["reason"]=DISK_WHY[row["why"]]
    elif tag == "diskend":
        if row["why"]>=len(DISK_WHY) or row["place"]>=len(DISK_PLACE):
            return None
        row.update(reason=DISK_WHY[row["why"]], step=DISK_PLACE[row["place"]])
    elif tag == "diskid":
        text=[b"".join(row[k].to_bytes(4,"big") for k in keys if k[0]==c and k[1:].isdigit()).decode("ascii","replace").strip() for c in "mf"]
        if any(not t.isprintable() for t in text):
            return None
        row.update(model=text[0], firmware=text[1], gb=round(row["sectors"]*row["bytes"]/1e9,1))
    elif tag == "diskpart":
        if not 1<=row["n"]<=16 or row["type"]>=len(DISK_TYPE):
            return None
        row["name"]=DISK_TYPE[row["type"]]
    elif tag == "powerbus":
        if row["why"]>=len(POWER_WHY) or row["pages"]>16 or not POWER_WHY[row["why"]]:
            return None
        row["reason"]=POWER_WHY[row["why"]]
    elif tag == "cpugov":
        if row["supply"]>2 or row["steps"]>6 or row["percent"]>100:
            return None
        row["power"]=SUPPLY[row["supply"]]
    elif tag == "unused":
        if row["there"] > 1 or max(row["ran"], row["off"], row["stuck"]) > 7 or row["off"] & row["stuck"] or row["off"] | row["stuck"] != row["ran"]:
            return None
    elif tag == "cputime":
        if row["cluster"]>1 or row["mean"]>100 or row["now"]>6000 or row["decic"]>1500:
            return None
    elif tag == "cpulevels":
        if row["n"]>1 or row["from"]%8 or row["from"]>24:
            return None
    elif tag == "cpuclock":
        if not 1<=row["round"]<=60 or max(row[f"c{i}"] for i in range(12))>10000:
            return None
    elif tag == "btsecurity":
        if row["smperr"]>255:
            return None
    elif tag == "smmu":
        phases = ("waiting", "capabilities", "layout", "queue", "directory", "ownership",
                  "translations", "invalidate", "publish", "synchronize", "mapped")
        if (row["step"] >= len(phases) or max(row["fmt"],row["model"]) > 3 or
                max(row["split"],row["span"],row["qlog"]) > 31 or row["width"] > 63 or
                max(row["prior"],row["flags"]) > 15 or row["undo"] > 2 or
                max(row["fresh"],row["live"]) > 1 or row["cause"] > 255 or
                row["blocks"] not in (0,15,31,63) or (row["live"] and
                (row["step"] != 10 or not row["blocks"] or row["undo"] or
                 (row["prior"]==13 and (row["syncs"] not in (0,3) or row["fresh"] or row["cause"])) or
                 (row["prior"]!=13 and not row["syncs"])))):
            return None
        row.update(phase=phases[row["step"]], mapped_mib=2*row["blocks"] if row["live"] else 0,
                   rollback=("none","restored","not-confirmed")[row["undo"]])
    elif tag == "btscan":
        if (row["converted"] > row["extended"] or row["scanerr"] > 0xffffff or
                max(row["connectable"],row["replies"],row["names"]) > row["legacy"]+row["extended"]):
            return None
    elif tag == "btpair":
        if row["last"] > 65535 or row["reason"] > 255:
            return None
    elif tag == "btspeed":
        if not {row["now"], row["found"]} <= {0, 115200, 3200000} or row["answer"] > 2 or row["reset"] > 3:
            return None
        row["after_reset"] = ("untried", "stays", "falls-after-the-answer", "falls-before-the-answer")[row["reset"]]
    elif tag == "btflow":
        if row["air"] > 3:
            return None
    elif tag == "btos":
        if row["granted"] > row["queries"]:
            return None
        row["ready_seen"] = bool(row["granted"])
    elif tag == "wlan":
        stages = ("waiting-for-pcie", "checking-handoff", "efi-bar-or-mhi",
                  "firmware-read", "firmware-hash", "endpoint-recheck", "bar-map",
                  "dma-reservation", "smmu", "dma-pool", "route-changed", "mhi",
                  "hardware-ready", "worker", "starting-ath12k", "ath12k-error", "running")
        w = row["window"]
        order, base, slot = w >> 24, (w >> 16) & 255, w & 511
        if (row["stage"] >= len(stages) or row["files"] not in (0,1,3,7) or
                row["gate"] > 3 or row["sidbits"] > 63 or row["mmu"] > 127 or row["mhi"] & ~0xff05 or
                any(not (s <= 16 or 129 <= s <= 256) for s in (slot, row["aperture"])) or
                order > 3 or (not order and base) or
                (order and (base < 144 or base % (1<<order) or base+(1<<order)>255))):
            return None
        row.update(step=stages[row["stage"]], dma_mib=(16 << order) if order else 0,
                   bar_assigned=bool(w & 16384), mhi_confirmed=bool(w & 32768),
                   same_aperture=bool(slot and slot==row["aperture"]),
                   dma_gate=("not-blocked","unstable-or-invalid","translation-active","abort-or-updating")[row["gate"]])
    elif tag == "wifilist":
        if (row["longest"] > 128 or bool(row["lists"]) != bool(row["longest"]) or
                row["longest"] > row["records"] or row["lists"] > row["records"]):
            return None
    elif tag == "network":
        if any(row[k]>1 for k in ("auth","attached","server")):
            return None
    elif tag == "bridge":
        reasons = ("none", "parf-map", "unverified-aperture", "power-changed", "dbi-map",
                   "root-or-efi-identity", "class", "bus-number", "capability-list",
                   "link-down-or-training", "ecam-changed", "atu-map", "cfg0-ambiguous-or-absent",
                   "unstable-link", "endpoint-id")
        if (row["reason"] >= len(reasons) or row["route"] > 2 or row["bases"] > 63 or
                row["klass"] > 65535 or row["header"] > 127 or row["buses"] > 0xffffff or
                row["cap"] > 236 or row["cap"] % 4 or row["ltssm"] > 1 or row["slot"] > 4):
            return None
        row["path"] = ("none", "dbi-atu", "ecam-64")[row["route"]]
        row["stop"] = reasons[row["reason"]]
    elif tag == "wcn":
        value = row["boot"]
        step = value & 15
        restored = (value >> 20) & 3
        if (value & ~0xf3fff57 or step > 7 or restored == 3 or row["current"] > 15 or
                (step < 3 and restored) or (step >= 4 and not restored) or
                (step < 6 and value & 0xff50) or (step < 7 and value & 0xf0000) or
                (step < 2 and value >> 24)):
            return None
        row["phase"] = ("not-probed", "header", "resource", "decode", "registers",
                        "mhi-version", "mhi-state", "bhi-environment")[step]
        row["mem_restore"] = ("unchanged", "verified", "failed")[restored]
        row["same_bar"] = bool(row["current"] and row["current"] == value >> 24)
        if step >= 6:
            row.update(mhi_state=(value>>8)&255, ready=bool(value&16), system_error=bool(value&64))
        if step == 7:
            row["execution_environment"] = (value>>16)&15
    elif tag == "receive":
        if (row["identity"] > 2 or row["step"] > 6 or row["result"] > 260 or
                max(row["stopped"],row["reset"]) > 261 or
                (row["step"] > 1 and (row["identity"] != 1 or not row["reset"])) or
                (row["step"] < 5 and row["stopped"]) or
                (row["step"] < 2 and row["reset"])):
            return None
        row["phase"] = ("controller-not-ready", "local-identity", "event-mask", "le-mask",
                        "passive-parameters", "timed-enable", "listening")[row["step"]]
        row["h4_eligible"] = row["reset"] == 1
    elif tag == "transport":
        if (not 1 <= row["state"] <= 4 or max(row["node"],row["opened"]) > 1 or
                (row["opened"] and not row["node"]) or (row["events"] and not row["inbound"])):
            return None
        row["phase"] = ("", "worker-failed", "tty-only", "io-service", "stopped")[row["state"]]
    elif tag == "sources":
        if (not row["devices"] >= row["sensors"] >= row["builtin"] >= row["missing"]+row["invalid"] or
                row["kind"] > 3 or (row["kind"] and not row["builtin"])):
            return None
        row["source"] = ("none", "acceleration", "gravity", "simple-orientation")[row["kind"]]
    elif tag == "queues":
        if row["valid"] > 3 or max(row["desc"],row["txlen"],row["rxlen"]) > 0x200000:
            return None
        for bit, prefix in ((1,"tx"), (2,"rx")):
            n, pending = row[prefix+"len"], row[prefix+"pending"]
            if row["valid"] & bit:
                if row["desc"] < 16 or n < 16 or (n|pending)&7 or pending >= n:
                    return None
            elif pending:
                return None
    elif tag == "pcie":
        if (row["enabled"] > 15 or row["config"] & ~row["enabled"] or row["msi"] > 7 or
                row["vectors"] not in (0, 1, 2, 4, 8, 16, 32, 64, 128) or row["bar"] > 7):
            return None
        row["power_complete"] = all(row[k] & 0x18000 == 0x10000 for k in ("cfgstatus", "confirm"))
    elif tag == "edl":
        if (row["why"] >= len(EDL) or row["credit"] > 1 or row["frames"] > 11 or row["ibs"] > 7 or
                max(row[k] for k in ("event", "length", "code", "subcode")) > 255):
            return None
        row["reason"] = EDL[row["why"]]
    elif tag == "hci":
        if (max(row["features"],row["buffers"]) > 5 or row["le"] > 1 or
                max(row["mtu"],row["packets"]) > 65535 or (row["features"] != 5 and (row["le"] or row["buffers"])) or
                (row["buffers"] != 5 and (row["mtu"] or row["packets"]))):
            return None
    elif tag == "directory":
        if row["cache"] > 3 or row["cached"] > 31 or (row["cached"] and row["cache"] != 3):
            return None
    elif tag == "motion":
        if (row["stage"] >= len(MOTION) or max(row["direction"],row["target"]) > 4 or
                row["flat"] > row["samples"] or bool(row["turns"]) != (row["target"] < 4) or
                5*row["turns"] > row["samples"]):
            return None
        row["step"] = MOTION[row["stage"]]
    elif tag == "dpcd":
        if row["depth"] > 31 or row["bytes"] > 2:
            return None
    elif tag == "layout":
        if (row["report"] > 255 or row["tip"] > 65535 or
                any(row[k+"bits"] > 16 or row[k+"pos"] + row[k+"bits"] > 65536 or
                    row[k+"max"] >= 1 << row[k+"bits"] for k in ("x", "y"))):
            return None
    elif tag == "sensor":
        if row["stage"] >= len(SENSOR) or row["items"] > 31 or (row["items"] and row["stage"] != 6):
            return None
        row["step"] = SENSOR[row["stage"]]
        names = ("smp2p-in", "smp2p-out", "glink-desc", "glink-tx", "glink-rx")
        row["entries"] = [label for i, label in enumerate(names) if row["items"] & (1 << i)]
    elif tag == "qca":
        if (row["ver"] >= len(QCA) or row["bidresult"] >= len(QCA) or
                row["bid"] >= 65535 or row["rom"] >= 65535 or row["patch"] > 65535 or
                bool(row["rom"]) != (row["ver"] == 5) or (row["patch"] and not row["rom"]) or
                bool(row["bidresult"]) != bool(row["rom"]) or bool(row["bid"]) != (row["bidresult"] == 5)):
            return None
        row["version_reply"] = QCA[row["ver"]]
        row["board_reply"] = QCA[row["bidresult"]]
    elif tag == "temp":
        ch, mask, err = row["channel"], row["mask"], row["error"]
        if not row["scan"] or ch > 16 or mask > 65535 or err > 13 or row["raw"] > 65535:
            return None
        if not ch:
            if mask != row["raw"] or (err and mask) or row["decic"]:
                return None
        elif not mask & (1 << (ch - 1)):
            return None
        elif not err:
            if not 2331 <= row["raw"] <= 4231 or row["decic"] != row["raw"] - 2731:
                return None
            row["celsius"] = row["decic"] / 10
        elif row["decic"]:
            return None
    elif tag == "vary":
        if row["asked"] > 3 or row["unread"] > 31 or max(row[k] for k in ("dprev", "ports", "spread", "psr", "psrcaps", "psron", "replay")) > 255:
            return None
        # None: not known. The panel follows refreshes of any length if it may ignore the timing in the stream.
        asked = lambda bit, value: value if row["asked"] & 1 and not row["unread"] & bit else None
        row.update(follows=asked(1, bool(row["ports"] & 64)), told=asked(2, bool(row["spread"] & 128)), self_refresh=asked(4, row["psr"]),
                   panel_replay=asked(16, bool(row["replay"] & 1)))
    elif tag == "screen":
        if max(row.values()) > 4095 or row["refused"] > 1 or row["shown"] > row["given"]:
            return None
    elif tag == "panel":
        if row["stage"] >= len(PANEL) or row["clocks"] > 15 or row["maximum"] > 65535:
            return None
        if row["stage"] == 11 and not 0 < row["level"] <= row["maximum"]:
            return None
        row["step"] = PANEL[row["stage"]]
        row["change_verified"] = row["stage"] == 11 and row["writes"] > 0
    elif tag == "touchkinds":
        if row["places"] > 10 or sum(row[k] for k in ("screens", "pens", "trackpads", "digitizers", "others")) > 16:
            return None
        row.update(pen=bool(row["pens"]), marks_palms=bool(row["places"]))
    elif tag == "touchpower":
        if row["known"] > 3 or (row["before"] | row["raised"]) & ~row["known"]:
            return None
    elif tag == "touch":
        if (row["stage"] >= len(TOUCH) or row["dlen"] > 4096 or row["state"] > 9 or
                row["gpio"] > 7 or row["clocks"] > 31 or row["failure"] > 7):
            return None
        row["step"] = TOUCH[row["stage"]]
    elif tag == "input":
        if (row["applied"] > 3 or row["target"] > 3 or row["zones"] > 15 or
                row["lifts"] > row["contacts"] or row["contacts"] > 10 * row["sent"]):    # ten fingers a report since 27.3-0.0.8
            return None
        row["corners"] = [k for i,k in enumerate(("TL", "TR", "BL", "BR")) if row["zones"] & (1 << i)]
        row["degrees"] = row["applied"] * 90
    elif tag == "radio":
        if row["known"] > 7 or row["levels"] & ~row["known"]:
            return None
    elif tag == "wifi":
        if (row["stage"] >= len(WIFI) or row["match"] != int(row["stage"] == 8) or
                row["pm"] > 4 or row["cmd"] > 7):
            return None
        row["step"] = WIFI[row["stage"]]
    elif tag == "bt":
        if row["stage"] >= len(STAGES) or row["result"] >= len(BT) or row["rx"] > 258:
            return None
        if row["result"] == 5 and (row["stage"] != 9 or row["tx"] != 4 or row["rx"] != 15 or
                                   row["status"] or not 0 < row["hci"] < 255):
            return None
        row["step"] = STAGES[row["stage"]]
        row["response"] = BT[row["result"]]
    if tag == "uart":
        if (row["source"] > 2 or row["proof"] > 31 or row["reject"] > 63 or
                any(row[k] > 0xffff for k in ("flags", "rxsize", "txsize")) or
                any(row[k] > 255 for k in ("parity", "lines", "rev", "type", "general", "index"))):
            return None
        row["origin"] = ("unresolved", "descriptor", "SUBR/_INI")[row["source"]]
        row["verified"] = [name for bit, name in PROOF.items() if row["proof"] & bit]
        row["reasons"] = [name for bit, name in REJECT.items() if row["reject"] & bit]
        flags = row["flags"]
        row["flow"] = ("none", "rts-cts", "xon-xoff", "reserved")[flags & 3] if row["rev"] else "unknown"
        row["data_bits"] = (5, 6, 7, 8, 9, None, None, None)[(flags >> 4) & 7] if row["rev"] else None
        row["stop_bits"] = (None, 1, 1.5, 2)[(flags >> 2) & 3]
        direct = row["source"] == 1 and row["raw"] == 4000000
        dynamic = row["source"] == 2 and not row["raw"] and row["subr"] == 4000000 and row["proof"] == 31
        row["accepted"] = bool((direct or dynamic) and not row["reject"] and row["effective"] == 4000000
                               and flags in (0x34, 0x35) and not row["parity"] and row["rev"] in (1, 2))
    if tag == "probe":
        if row["stage"] >= len(STAGES):
            return None
        row["step"] = STAGES[row["stage"]]
        row["missing"] = [name for bit, name in FLAGS.items() if not row["acpi"] & bit]
        row["conflict"] = bool(row["acpi"] & 32)
        row["flow"] = ("rts-cts" if row["acpi"] & 16 else "none") if row["acpi"] & 4 else "unknown"
    if tag == "link":
        if row["error"] >= len(ERRORS):
            return None
        row["result"] = ERRORS[row["error"]]
        if not any(row[k] for k in ("error", "cid", "tx", "rx", "version")):
            row["result"] = "not-attempted"
        row["query"] = COMMANDS.get(row["cid"], "none")
    if tag == "power":
        if (not row["n"] or not 0 < row["full"] < 0xffffffff or row["rem"] > row["full"] or
                row["pct"] != (row["rem"] * 100 + row["full"] // 2) // row["full"] or
                row["state"] > 15 or row["state"] & 3 == 3 or
                any(row[k] > 1 for k in ("ac", "unit", "validma", "published")) or
                row["changes"] >= row["n"] or row["history"] > 7 or row["history"] & 1 != row["ac"]):
            return None
        row["capacity_unit"] = "mAh" if row["unit"] else "mWh"
        row["charging"] = bool(row["state"] & 2)
        row["discharging"] = bool(row["state"] & 1)
        if not row["validma"]:
            row["ma"] = None
        for key in ("mv", "rate"):
            if row[key] == 0xffffffff:
                row[key] = None
    return tag, row


def summaries(rows):
    boots = {}
    for raw in rows:
        boot = raw.get("bootUUID")
        event = decode(raw.get("eventMessage") or "")
        if not boot or not event:
            continue
        tag, values = event
        record = boots.setdefault(boot, {"boot": len(boots) + 1, "samples": [], "errors": [],
                                         "result": "incomplete"})
        if tag == "temp":
            # Start each mask with a fresh set. Missing readings never carry over.
            if not values["channel"]:
                record["thermal"] = dict(scan=values["scan"], mask=values["mask"], error=values["error"],
                                         readings={}, failed={})
            elif "thermal" in record:
                t = record["thermal"]
                if values["scan"] == t["scan"] and values["mask"] == t["mask"]:
                    key = str(values["channel"])
                    if values["error"]:
                        t["failed"][key] = values["error"]
                        t["readings"].pop(key, None)
                    else:
                        t["readings"][key] = values["celsius"]
                        t["failed"].pop(key, None)
        elif tag == "diskpart":
            record.setdefault("partitions",[]).append(values)
        elif tag == "charger":
            record.setdefault("charger", []).append(values)
        elif tag == "tempname":
            record.setdefault("sensor_names", {})[str(values["channel"])] = values["name"] or None
        elif tag in FIELDS and tag not in ("power", "uart", "probe", "link"):
            record[tag] = values
        elif tag == "power":
            # Never combine a stale link or a previous boot's edge with this reading.
            if record["samples"] and record["samples"][-1]["n"] >= values["n"]:
                continue
            record["samples"].append(values)
            record["result"] = "reading"
        elif tag == "worker failed":
            record["result"] = "worker-failed"
        elif tag == "uart":
            record["uart"] = values
        elif tag == "probe":
            record["probe"] = values
            if values["step"] != "running":
                record["result"] = "blocked-" + values["step"]
        elif tag == "link":
            record["link"] = values
            if values["error"]:
                record["errors"].append(values)
                record["result"] = "query-" + values["result"]
    for record in boots.values():
        probe = record.get("probe", {})
        link = record.get("link", {})
        uart = record.get("uart")
        if (uart and record["result"] == "reading" and
                (not uart["accepted"] or uart["flow"] != probe.get("flow"))):
            record["result"] = "inconsistent-uart"
        if (record["result"] == "reading" and probe.get("step") == "running" and
                not probe["missing"] and not probe["conflict"] and link.get("version") and
                link["version"] != 0xffffffff and not link["error"]):
            last = record["samples"][-1]
            if not last["published"]:
                record["result"] = "read-only-no-publisher"
            elif last["changes"] >= 2 and last["history"] in (2, 5):
                record["result"] = "ac-cycle-recorded"
            else:
                record["result"] = "awaiting-ac-cycle"
        if "tablet" in record:
            # These findings concern one boot. An endpoint or version reply is
            # evidence of transport only, never of association or pairing.
            thermal, inputs = record.get("thermal", {}), record.get("input", {})
            observed = record.get("touch", {}).get("step") == "running" and bool(inputs.get("lifts"))
            record["checks"] = {
                "temperature_channels": len(thermal.get("readings", {})),
                "brightness_readback": record.get("panel", {}).get("change_verified", False),
                "pointer_press_and_release": observed,
                "four_corners": observed and inputs.get("zones") == 15,
                "manual_turn": bool(inputs.get("turns")) and inputs.get("target") == inputs.get("applied"),
                "wifi_endpoint": record["tablet"]["efi_endpoint"] or bool(record.get("wifi", {}).get("match")),
                "bt_controller": record.get("bt", {}).get("response") == "version-reply" or
                    record.get("qca", {}).get("version_reply") == "ok",
            }
            if "motion" in record:
                m = record["motion"]
                record["checks"].update(
                    auto_turn=bool(m["turns"]) and m["target"] == inputs.get("applied"),
                    wifi_after_handoff=record.get("wifi", {}).get("step") == "endpoint-verified",
                    standard_hci=record.get("bt", {}).get("response") == "version-reply")
            checks = record["checks"]
            if "wcn" in record:
                w = record["wcn"]
                checks.update(wifi_mhi="mhi_state" in w and not w["system_error"] and
                              w["mem_restore"] == "verified",
                              wifi_same_bar=bool(record.get("wifi",{}).get("match")) and w["same_bar"])
            if "receive" in record:
                scan = record["receive"]
                tty = record.get("transport", {})
                checks.update(bt_receive=scan["step"] == 6 and bool(scan["adverts"]),
                              bt_host_open=bool(tty.get("opens")),
                              bt_host_io=all(tty.get(k,0) for k in ("opens","reads","writes","outbound","events"))
                              and not tty["errors"] and not tty["drops"])
            if "queues" in record:
                f = record["tablet"]["fabric"]
                checks.update(adsp_reserved=(f&0xc0)==0xc0, adsp_receive_queue=bool(record["queues"]["valid"]&2),
                              motion_samples=bool(record.get("motion",{}).get("samples")))
            if "reserve" in record:
                res=record["reserve"]
                checks["wifi_dma_reserved"]=bool(res["retained_mib"] and
                    res["retained_mib"]==record.get("wlan",{}).get("dma_mib"))
                checks["wifi_table_readback"]=bool(record.get("domain",{}).get("verified"))
            if "ranges" in record:
                checks["wifi_final_map"]=bool(record["ranges"]["sealed"] and
                    record.get("domain",{}).get("handoff")==2)
            if "btair" in record:
                checks.update(bt_named_connectable_seen=bool(record["btair"]["named"]),
                              bt_discoverable_seen=bool(record["btair"]["visible"]))
            if "btsecurity" in record:
                sec=record["btsecurity"]
                checks.update(bt_smp_started=bool(sec["requests"]),bt_smp_rejected=bool(sec["rejected"]))
            if "smmu" in record:
                d=record["smmu"]
                checks["wifi_translated"]=bool(d["prior"]!=13 and d["live"] and d["step"]==10 and d["syncs"])
                if checks["wifi_translated"] and "wlan" in record:
                    record["wlan"]["dma_gate"]="private-stage-1"
                if "stage2" in record:
                    s=record["stage2"]
                    walk=record.get("walk",{})
                    wlan=record.get("wlan",{})
                    reused=bool(d["prior"]==13 and d["live"] and d["step"]==10 and not d["syncs"] and
                                not d["cause"] and not d["undo"] and not d["fresh"] and
                                s["method"] and not s["error"] and s["oas"] and s["granule_kib"] and
                                walk.get("passes",0) and walk.get("s2ap")==3 and
                                walk.get("okmib")==2*d["blocks"]==wlan.get("dma_mib",0)-2 and
                                checks.get("wifi_final_map") and checks.get("wifi_table_readback") and
                                not record.get("domain",{}).get("rejected") and wlan.get("gate")==2)
                    checks["wifi_stage2_reused"]=reused
                    if reused:
                        checks["wifi_translated"]=True
                        wlan["dma_gate"]="existing-stage-2-"+s["selection"]
                    if "binding" in record:
                        p=record["binding"]
                        edge=record.get("handover",{})
                        revision=record.get("revision",{}).get("build")
                        a=record.get("aliases",{})
                        audited=bool(a and not a["detail"] and a["unique"] and
                                     bool(a["shared"])==bool(a["cloned"])==bool(a["moved"]))
                        private=bool((revision==10 or (revision in (11,12,13,14,15,16) and audited)) and
                            edge.get("policy")==1 and edge.get("complete") and p["gate"]==4 and
                            record.get("cmdq",{}).get("idle") and
                            p["state"]==13 and not p["reason"] and not p["refusal"] and
                            p["phase"]==3 and p["guards"]==127 and p["passes"]==2 and
                            p["streams"] and p["tagged"] and p["dirty"] and d["prior"]==13 and
                            d["live"] and d["step"]==10 and d["syncs"]==3 and not d["undo"] and
                            not d["cause"] and not s["method"] and s["error"] in (7,9,13) and
                            2*d["blocks"]==wlan.get("dma_mib",0)-2 and wlan.get("gate")==2 and
                            checks.get("wifi_table_readback") and checks.get("wifi_final_map"))
                        checks["wifi_private_stage2"]=private
                        if revision in (11,12,13,14,15,16):
                            checks["wifi_private_leaf"]=bool(private and a["moved"])
                        if private:
                            checks["wifi_translated"]=True
                            wlan["dma_gate"]="private-stage-2"
            if "btscan" in record:
                scan=record["btscan"]
                checks.update(bt_inquiry_seen=bool(scan["classic"]),
                              bt_connectable_seen=bool(scan["connectable"]), bt_name_seen=bool(scan["names"]))
            if "btpair" in record:
                pair=record["btpair"]
                checks.update(bt_connection_seen=bool(pair["links"]), bt_ssp_complete=bool(pair["ssp"]),
                              bt_encryption_seen=bool(pair["secure"]))
            if "btos" in record:
                btos=record["btos"]
                checks.update(bluetool_ready=bool(btos["listening"] and btos["granted"]),
                              bluetool_script=bool(btos["ok"]))
            if "wlan" in record:
                w=record["wlan"]
                net=record.get("network",{})
                record["auto_rotation"]="pending"
                checks.pop("auto_turn",None)
                checks.update(wifi_same_bar=w["same_aperture"], wifi_firmware_files=w["files"]==7,
                              wifi_started=w["stage"]==16, wifi_scan=bool(net.get("scans")),
                              wifi_bss_seen=bool(net.get("bss")),
                              wifi_client=bool(net.get("auth") and net.get("server") and net.get("attached")))
                if record.get("revision",{}).get("build") in (15,16,17,18,19,20,21,22):
                    uc = record.get("wifiuc")
                    results = record.get("wifilist")
                    join = record.get("wifijoin")
                    if uc:
                        checks.update(wifi_client_opened=bool(uc["opened"]),
                                      wifi_client_used=bool(uc["dispatched"]),
                                      wifi_ioctl_results=bool(uc["fallback"]))
                    if results:
                        checks.update(wifi_records_copied=bool(results["records"]),
                                      wifi_list_ended=bool(results["lists"]),
                                      wifi_list_complete=bool(uc and uc["dispatched"] and results["lists"]
                                                              and results["records"] and not results["faults"]),
                                      wifi_cache_notified=bool(results["updates"]))
                    if join:
                        checks.update(wifi_join_requested=bool(join["joins"]),
                                      wifi_link_seen=bool(join["linked"] or net.get("connection")==6))
                if record.get("revision",{}).get("build") in (12,13,14,15,16,17,18,19,20,21,22) and "startup" in record:
                    start=record["startup"]
                    load=record.get("download",{})
                    pre=record.get("preflight",{})
                    path=record.get("smmu",{})
                    steps=start["milestones"]
                    checks["wifi_mapping_restored"]=bool(
                        pre.get("moved")==1 and pre["syncs"]==3 and pre["blocks"]==path.get("blocks")
                        and record.get("binding",{}).get("state")==14 and path.get("undo")==1
                        and path.get("syncs")==5 and not path.get("live"))
                    if record["revision"]["build"] in (13,14) and "delivery" in record:
                        delivery=record["delivery"]
                        checks["wifi_contexts_synced"]=delivery["contexts"]==7
                        checks["wifi_first_readback"]=bool(delivery["reread"]&1)
                        checks["wifi_first_programmed"]=delivery["txmatch"]==7 and "bhi-submit" in steps
                        checks["wifi_image_readback"]=bool(delivery["reread"]&2)
                    if record["revision"]["build"] in (14,15,16,17,18,19,20,21,22):
                        if "eventq" in record:
                            q=record["eventq"]
                            checks["wifi_smmu_fault_seen"]=True if q["matched"] else (
                                False if q["quality"]==3 and "bhi-reply" in steps else None)
                        if "traffic" in record:
                            t=record["traffic"]
                            for key in ("cardreads","carddata","rootreads","rootdata"):
                                checks["wifi_"+key]=bool(t[key]) if t[key] is not None else None
                    checks["wifi_bhi_complete"]=bool(load.get("firstkib")==512 and
                        load.get("bhi")==2 and "bhi-submit" in steps and "bhi-reply" in steps
                        and start["first_error"]!="bhi-reply")
                    checks["wifi_bhie_complete"]=bool(load.get("chunks")==12 and
                        load.get("bhie")==2 and "bhie-submit" in steps and "bhie-reply" in steps
                        and start["first_error"]!="bhie-reply")
                    checks["wifi_mission"]=bool("mission" in steps and not start["failed"]
                                                and w["stage"]==16)
        yield record


def picker_summary(events):
    """Group only numeric events from the optional native picker, never raw addresses."""
    groups = {}
    names = ("unused", "central-state", "inquiry-start", "scan-finished", "classic-found",
             "inquiry-end", "le-found", "pair-request", "le-connect", "le-timeout",
             "pair-result", "le-result", "le-disconnect", "app-start", "inquiry-running",
             "le-updated", "classic-stage", "ssp-status", "gatt-services", "gatt-characteristics",
             "gatt-read", "gatt-result", "inquiry-stop", "pair-timeout", "scan-status", "app-closed",
             "pair-prompt", "pair-decision", "le-probe-timeout", "inquiry-retry")
    for event in events:
        boot = event.get("bootUUID")
        if not boot or event.get("subsystem") != "org.surfacedarwin.bluetooth":
            continue
        match = re.fullmatch(r"Surface M65 finder event=([0-9]{1,2}) result=(-?[0-9]{1,10}) count=([0-9]{1,3})",
                             event.get("eventMessage") or "")
        if not match:
            continue
        tag, result, count = map(int, match.groups())
        if not 0 < tag < len(names) or not -(1<<31) <= result < 1<<31 or count > 256:
            continue
        if tag in (6, 10, 11) and (result not in (0, 1) if tag==6 else count>1):
            continue
        values = groups.setdefault(boot, dict(boot=len(groups)+1, events={}, classic_paired=False,
                                               le_link_seen=False, connectable_reports=0))
        totals = values["events"].setdefault(names[tag], dict(times=0))
        totals.update(times=totals["times"]+1, last_result=result, last_count=count)
        if tag in (6,15) and result==1:
            values["connectable_reports"]+=1
        if tag==10 and not result and count==1:
            values["classic_paired"]=True
        if tag==11 and not result and count==1:
            values["le_link_seen"]=True
    return list(groups.values())


def picker_files(data):
    """Read only regular files from the per-login numeric picker journal."""
    data=Path(data)
    users=data/"Users"
    if users.is_symlink() or not users.is_dir():
        return
    dev=data.stat().st_dev
    if users.stat().st_dev!=dev:
        return
    session=0
    for home in sorted(users.iterdir()):
        try:
            directory=home/"Library"/"Logs"
            if any(d.is_symlink() or not d.is_dir() or d.stat().st_dev!=dev
                   for d in (home,home/"Library",directory)):
                continue
            for path in sorted(directory.glob("SurfaceBluetooth-r6-[0-9][0-9].log")):
                if not stat.S_ISREG(path.lstat().st_mode):
                    continue
                fd=os.open(path,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK)
                with os.fdopen(fd,"rb") as stream:
                    meta=os.fstat(fd)
                    if (not stat.S_ISREG(meta.st_mode) or meta.st_dev!=dev or meta.st_nlink!=1 or
                            meta.st_size>2048*96 or meta.st_mode&0o077):
                        continue
                    body=stream.read(2048*96)
                    if not body.startswith(b"Surface M65 finder event=13 result=6 count=0\n"):
                        continue
                    session+=1
                    for line in body.splitlines(keepends=True)[:2048]:
                        if line.endswith(b"\n"):
                            yield {"bootUUID":str(session),"subsystem":"org.surfacedarwin.bluetooth",
                                   "eventMessage":line[:-1].decode("ascii","replace")}
        except (PermissionError,FileNotFoundError):
            continue


def picker_logs(directory):
    cmd = ["/usr/bin/log","show","--directory",str(directory),"--style","ndjson",
           "--no-pager","--predicate",'subsystem == "org.surfacedarwin.bluetooth" AND category == "discovery"']
    with subprocess.Popen(cmd, stdout=subprocess.PIPE) as proc:
        for line in proc.stdout:
            if line.startswith(b"{") and b'"bootUUID"' in line:
                yield json.loads(line)
        if proc.wait():
            raise RuntimeError("Cannot read the picker event log")


def read_logs(directory):
    cmd = ["/usr/bin/log", "show", "--directory", str(directory), "--style", "ndjson",
           "--info", "--debug", "--no-pager", "--predicate", 'eventMessage CONTAINS "Surface M61 "']
    with subprocess.Popen(cmd, stdout=subprocess.PIPE) as proc:
        for line in proc.stdout:
            if line.startswith(b"{") and b'"bootUUID"' in line:
                yield json.loads(line)
        if proc.wait():
            raise RuntimeError("Cannot read the desktop unified log")


def by_version(files):
    """27.3-0.0.2 before 27.3-0.0.10, and a version's first boot, which has no number, before the others."""
    return sorted(files, key=lambda f: [int(n) for n in re.findall(r"\d+", f.name)])


def journals(data):
    """Read only regular, capped numeric journals. Ignore incomplete final lines."""
    directory = data
    for name in ("private", "var", "log"):
        directory /= name
        if directory.is_symlink() or not directory.is_dir():
            return
    # rc14: after the 64 two-digit names, four digits (Journal.h).
    for file in sorted(directory.glob("surface-m61-[0-9][0-9].log")) + sorted(directory.glob("surface-m61-[0-9][0-9][0-9][0-9].log")) + by_version(directory.glob("surface-devices-*.log")):
        if not stat.S_ISREG(file.lstat().st_mode):
            continue
        fd = os.open(file, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
        with os.fdopen(fd, "rb") as stream:
            meta = os.fstat(fd)
            if not stat.S_ISREG(meta.st_mode) or meta.st_size > 512*1024:
                continue
            data=stream.read(512*1024)
            if len(data)>65536 and not data.startswith((b"Surface M61 loaded\nSurface M61 revision build=5\n",
                                                   b"Surface M61 loaded\nSurface M61 revision build=6\n",
                                                   b"Surface M61 loaded\nSurface M61 revision build=7\n",
                                                   b"Surface M61 loaded\nSurface M61 revision build=8\n",
                                                   b"Surface M61 loaded\nSurface M61 revision build=9\n",
                                                   b"Surface M61 loaded\nSurface M61 revision build=10\n",
                                                   b"Surface M61 loaded\nSurface M61 revision build=11\n",
                                                   b"Surface M61 loaded\nSurface M61 revision build=12\n",
                                                   b"Surface M61 loaded\nSurface M61 revision build=13\n",
                                                   b"Surface M61 loaded\nSurface M61 revision build=14\n",
                                                   b"Surface M61 loaded\nSurface M61 revision build=15\n",
                                                   *(b"Surface M61 loaded\nSurface M61 revision build=%d\n" % n for n in (16,17,18,19,20,21,22)))):
                continue
            for raw in data.splitlines(keepends=True):
                if raw.startswith(b"Surface M61 ") and raw.endswith(b"\n"):
                    yield {"bootUUID": file.name, "eventMessage": raw.decode("ascii", "replace")}


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory", type=Path, help="read-only Data mount or its private/var/db/diagnostics")
    p.add_argument("--firmware", type=Path, help="compare each boot with an extracted 2076 release offline")
    p.add_argument("--picker", action="store_true", help="show only foreground Bluetooth picker counters")
    args = p.parse_args()
    path = args.directory
    if args.picker:
        volume=path.parents[3] if path.name=="diagnostics" and len(path.parents)>=4 else path
        sessions=picker_summary(picker_files(volume))
        if sessions:
            for entry in sessions:
                entry["session"]=entry.pop("boot")
            print(json.dumps(sessions,indent=2))
            p.exit(0)
        if path.name != "diagnostics":
            path /= "private/var/db/diagnostics"
        if not path.is_dir():
            p.error("Specify the Data volume or the diagnostics directory")
        print(json.dumps(picker_summary(picker_logs(path)), indent=2))
        p.exit(0)
    results = list(summaries(journals(path))) if path.name != "diagnostics" else []
    if not results or results[-1]["result"] == "incomplete":
        if (path / "private/var/db/diagnostics").is_dir():
            path /= "private/var/db/diagnostics"
        if path.is_dir() and path.name == "diagnostics":
            results = list(summaries(read_logs(path))) or results
        elif not results:
            p.error("Expected the Data volume or its diagnostics directory")
    if not results:
        p.exit(2, "No complete M6 records found. Battery state remains unknown.\n")
    if args.firmware:
        import firmware
        inventory = firmware.inventory(args.firmware)
        for boot in results:
            if "tablet" in boot:
                boot["bt_firmware"] = firmware.match(inventory, boot)
    print(json.dumps(results, indent=2))
