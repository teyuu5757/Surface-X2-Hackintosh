#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Decode an M7 r1–r6 journal. A completed CP readback never implies Metal support."""
import argparse
import json
import os
from pathlib import Path
import re
import runpy
import stat

PROBE = runpy.run_path(str(Path(__file__).resolve().parents[1] / "surface-m6/probe.py"))
STAGES = ("no-checkpoint evidence payload allocation command-db power clocks ownership "
          "mapping firmware hfi-ready performance bandwidth core start vote graphics "
          "engine ring fill readback cleanup complete").split()
FIELDS = {
    "boot": "rev session evidence display args gmu sqe aqe",
    "step": "step stage us reg value idle hfi ack error",
    "desktop": "frames mean_us peak_us over16 cpu",
    "votes": "phase keys gfx cx",
    "power": "initial pll fail last scm slices chip gmem fw gx",
    "iommu": "cr id0 id1 id2 pages tables bind reject fsr gfsr",
    "route": "index smr s2cr control",
    "clocks": "on indirect cb0 cb1 xo0 xo1 rs0 rs1 hub lock gmu_cfg failed_value undo",
    "micro": "sub available scm_status fuses armed boot_result hfi_result ao index_log ready",
    "queue": "count reason echo wait_us txr txw rxr rxw",
    "reply": "stage id request wait_us txr txw rxr rxw reason raw",
    "engine": ("stage event phase el mode region control switch sqe_ctl rb_ctl rptr wptr "
               "irq fault busy"),
    "drain": ("stage event path why us sqe0 sqe1 idle client arbiter clear counter gx_off "
              "rpmh ao_busy stable reset mismatch routes sync banks undo"),
    "render": ("phase init tail pre_rptr pre_wptr mask secure sqe_state busy rptr wptr seen "
               "checked bad guard fence_guard first last_pixel"),
    "armed": "fw prior_ao table reset",
    "pages": "privileged shared cache dummy debug hfi_attrs ring",
    "trap": "stage bank fsr syn valid far_hi far_lo sid attrs",
    "fault": "gfx_fsr gmu_fsr gfx_syn gmu_syn controls",
    "shutdown": "cp slumber halt released",
    "result": "stop restore rptr wptr cookie seen bad cm3 cp irq elapsed pass",
}
HEX = set(("session evidence reg value idle hfi ack error keys gfx cx initial pll fail last "
           "slices chip fw gx cr id0 id1 id2 fsr gfsr smr s2cr control cookie seen cm3 cp irq "
           "scm_status fuses boot_result hfi_result ao index_log echo prior_ao table reset "
           "gfx_fsr gmu_fsr gfx_syn gmu_syn cache dummy debug hfi_attrs ring syn "
           "far_hi far_lo sid attrs request mask sqe_state busy first last_pixel "
           "mode region control sqe_ctl rb_ctl fault sqe0 sqe1 client arbiter clear counter "
           "gx_off rpmh ao_busy mismatch routes sync banks").split() + FIELDS["clocks"].split())
LIMIT = 512 * 1024
BOOT_TAGS = {1: 0x2700231b, 2: 0x2701231b, 3: 0x2702231b, 4: 0x2703231b, 5: 0x2704235b, 6: 0x2705235b}
DRAIN_EVENTS = ("ring", "bus", "slumber", "reset", "restore")
DRAIN_ERRORS = ("none sqe-halt gmu-idle bus-in-use client-ack arbiter-ack bus-release counter "
                "sleep-reply ao-busy gx-live cm3-reset controls detach unwire clocks device-fault").split()
RENDER_PHASES = ("not-started inspect bus-ready program start-cp init-ring init-idle check-target "
                 "submit-fill fence-wait fill-idle compare verified mode-check mode-readback").split()
CP_EVENTS = ("entry", "configured", "init-idle", "mode-readback", "before-fill", "readback", "before-stop")
COMMANDS = ((15, 17), (3, 160), (14, 2), (10, 1), (30, 4), (33, 3))
FSR_FORMAT = 0x600
R3_PAGES = dict(privileged=1031, shared=72, cache=0xe03, dummy=0xe03, debug=0xe03,
                hfi_attrs=0xe43, ring=0xe43)
CLOCK_REGISTERS = {
    0x100004: "GCC_GPU_CFG_AHB", 0x9080: "CX_GDSC", 0x93a4: "CB", 0x9008: "CXO_AON",
    0x9004: "RSCC_XO_AON", 0x100024: "GCC_GPU_GPLL0", 0x90bc: "AHB", 0x90e4: "CXO",
    0x100010: "GCC_GPU_GEMNOC_GFX", 0x90e8: "HUB_CX_INT", 0x93e8: "RSCC_HUB_AON",
    0x7000: "GPU_SMMU_VOTE", 0x90d4: "CX_GMU", 0x9318: "GMU_CMD", 0x931c: "GMU_CFG",
    0x93f0: "HUB_CMD", 0x93f4: "HUB_CFG", 0x0: "PLL0_MODE", 0x4: "PLL0_OPMODE",
}
MICRO = ("not-started", "ownership", "reset", "load", "version", "configuration",
         "boot", "hfi-init", "messaging", "graphics-request", "graphics-power")
REASONS = ("none", "invalid-command-queue", "invalid-response-queue", "response-length",
           "firmware-error", "ack-type", "ack-sequence", "ack-error", "hardware-fault", "timeout")


def read_log(path):
    fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW)
    with os.fdopen(fd, "rb") as f:
        st = os.fstat(fd)
        if not stat.S_ISREG(st.st_mode) or st.st_size > LIMIT:
            raise ValueError("invalid journal type or size")
        data = f.read(LIMIT+1)
        if len(data) != st.st_size:
            raise ValueError("journal changed during read")
        return data


def parse(line):
    parts = line.split(" ")
    if len(parts) < 3 or parts[0] != "M7":
        raise ValueError("invalid journal prefix")
    kind = "step" if parts[1].startswith("step=") else parts[1]
    names = FIELDS.get(kind, "").split()
    fields = parts[1 if kind == "step" else 2:]
    if not names or len(names) != len(fields):
        raise ValueError("invalid journal layout")
    values = {}
    for name, token in zip(names, fields):
        key, sep, raw = token.partition("=")
        if name == "raw" and key == name and sep:
            if raw == "-":
                values[name] = []
            elif re.fullmatch(r"[0-9a-fA-F]{8}(?:,[0-9a-fA-F]{8}){0,18}", raw):
                values[name] = [int(word, 16) for word in raw.split(",")]
            else:
                raise ValueError("invalid HFI word list")
            continue
        if key != name or not sep or not re.fullmatch("[0-9a-fA-F]{1,10}", raw):
            raise ValueError("invalid journal field")
        use_hex = name in HEX and not (name == "cp" and kind == "shutdown")
        value = int(raw, 16 if use_hex else 10)
        if value > 0xffffffff:
            raise ValueError("field overflow")
        values[name] = value
    return kind, values


def fault_detail(row):
    """Keep an unavailable or unstable address distinct from a valid zero IOVA."""
    fsr, syn, valid = row["fsr"], row["syn"], row["valid"]
    if (valid not in (0, 1) or not (fsr & ~FSR_FORMAT) or row["attrs"] > 4095
            or row["sid"] > 65535 or (valid and (not fsr & 0x1fe or fsr & ~0xc00007fe))
            or (not valid and any(row[k] for k in ("far_hi", "far_lo", "sid", "attrs")))):
        raise ValueError("invalid MMU fault sample")
    info = dict(row, iova=None, region=None, checkpoint=STAGES[row["stage"]],
                permission=bool(fsr & 8), translation=bool(fsr & 2))
    if valid:
        address = row["far_hi"] << 32 | row["far_lo"]
        if address == 0xffffffffffffffff:
            raise ValueError("invalid FAR")
        regions = ((0x4000, 0x400000, "firmware-cache"), (0x60000000, 0x60004000, "dummy"),
                   (0x60400000, 0x60407000, "debug"), (0x60800000, 0x60804000, "log"),
                   (0x60804000, 0x60808000, "hfi")) if row["bank"] else (
                   (0x10000000, 0x10040000, "graphics"),)
        info.update(iova=f"0x{address:016x}", level=syn & 3, privileged=bool(syn & 32),
                    access="instruction" if syn & 64 else "write" if syn & 16 else "read",
                    region=next((label for lo, hi, label in regions if lo <= address < hi), "outside"))
    return info


def reply_detail(row, previous):
    """Check the nested HFI header independently of the driver's ACK counter."""
    i = len(previous)
    reason = row["reason"]
    if i >= len(COMMANDS) or reason >= len(REASONS) or (i and previous[-1]["reason"]):
        raise ValueError("unexpected HFI response")
    cmd, size = COMMANDS[i]
    expected = (i+1) << 20 | size << 8 | cmd
    valid_stage = row["stage"] == 11+i if i < 5 else 15 <= row["stage"] <= 20
    if row["id"] != cmd or row["request"] != (0 if reason == 1 else expected) or not valid_stage:
        raise ValueError("HFI transaction mismatch")
    words = row["raw"]
    header = words[0] if words else 0
    length = header >> 8 & 255
    rx, end = row["rxr"], row["rxw"]
    if words and (rx > end or end >= 1024 or (rx | end) & 3 or
                  len(words) != min(19, end-rx, max(1, length))):
        raise ValueError("invalid HFI capture length")
    echo = words[1] if len(words) >= 2 and header & 255 != 100 else None
    error = (words[1] if header & 255 == 100 and len(words) >= 2 else
             words[2] if len(words) >= 3 else None)
    if not reason:
        tx = sum((n+3) & ~3 for _, n in COMMANDS[:i+1])
        consumed = sum((len(r["raw"])+3) & ~3 for r in previous)
        if (length < 3 or length != len(words) or header >> 16 & 15 != 1 or
                header & 255 not in (cmd, 126) or echo & 0xfff000ff != expected & 0xfff000ff or
                error != 0 or rx != consumed or row["txw"] != tx or row["txr"] > tx):
            raise ValueError("unverified HFI acknowledgement")
    return dict(row, status=REASONS[reason], declared=length, complete=bool(words) and length == len(words),
                ack_id=header & 255 if words else None, echo=echo, error=error, payload=words[3:])


def verify_engine(cp, result):
    """Require evidence both before normal-mode work and after device completion."""
    if len(cp) != 7 or [x["phase"] for x in cp] != [1, 3, 13, 14, 7, 11, 12]:
        raise ValueError("incomplete command processor history")
    if (result["boot"]["evidence"] != BOOT_TAGS[result["boot"]["rev"]] | 4 or result["power"]["scm"] != 3 or
            result["power"]["slices"] != 7 or result["power"]["gx"] & 3 or
            [result["iommu"][k] for k in ("id0", "id1", "id2")] != [0x7c017e19, 0x40000019, 0x5522]):
        raise ValueError("unexpected GPU platform")
    initial = cp[0]["mode"]
    transition = cp[2]["mode"]
    if initial > 1 or initial != result["render"]["secure"] or transition > initial:
        raise ValueError("unexpected GPU entry state")
    for i, sample in enumerate(cp):
        target = (0, 0, 10, 10, 10, 277, 277)[i]
        if (sample["el"] != 2 or sample["region"] or sample["control"] or
                sample["fault"] or sample["irq"] & ~1 or sample["busy"] == 0xffffffff or
                sample["mode"] != (initial, initial, transition, 0, 0, 0, 0)[i] or
                sample["switch"] != (transition if i >= 3 else 0) or
                sample["rptr"] != target or sample["wptr"] != target or
                (i and sample["rb_ctl"] & 0x3f3f != 0x20c) or
                (i < 2 and sample["sqe_ctl"] not in (0, 2, 3)) or
                (i >= 2 and sample["sqe_ctl"] != 1) or (i == 2 and sample["busy"] & ~1)):
            raise ValueError("unverified command processor state")


def verify_pixels(draw, r, rev, phase):
    if (phase != "verified" or draw["checked"] != 256 or draw["init"] != 10 or
            draw["tail"] != 277 or draw["sqe_state"] & 3 != 1 or draw["busy"] & ~1 or
            draw["first"] != 0xff178ad3 or draw["last_pixel"] != 0xff178ad3 or
            (rev == 4 and draw["secure"]) or r["bad"] or r["seen"] != r["cookie"] or not r["cookie"] or
            r["rptr"] != 277 or r["wptr"] != 277 or
            any(draw[k] for k in ("pre_rptr", "pre_wptr", "mask", "guard", "fence_guard")) or
            any(draw[k] != r[k] for k in ("rptr", "wptr", "seen", "bad"))):
        raise ValueError("unverified pixel or fence guard")


def verify_drain(history, cp):
    """Require ordered evidence through the point where the wired pool can be reused."""
    if len(history) != 5 or cp[-1]["busy"] & ~1:
        raise ValueError("incomplete GPU shutdown")
    for i, sample in enumerate(history, 1):
        if (sample["path"] != 1 or sample["why"] or sample["sqe0"] != 1 or sample["sqe1"] != 1 or
                sample["mismatch"] or sample["undo"] or sample["reset"] != int(i >= 4) or
                sample["stable"] != (2 if i >= 3 else 0) or
                [sample[k] for k in ("routes", "sync", "banks")] != ([7, 3, 3] if i == 5 else [0, 0, 0])):
            raise ValueError("unverified resource restoration")
        if i == 1:
            if any(sample[k] for k in ("idle", "client", "arbiter", "clear", "counter", "gx_off")):
                raise ValueError("premature bus halt")
            continue
        if (any(sample[k] == 0xffffffff for k in ("client", "arbiter", "counter", "gx_off", "rpmh")) or
                sample["idle"] not in (0, 3) or (sample["idle"] == 3 and not sample["gx_off"] & 1) or
                not sample["client"] & 1 or not sample["arbiter"] & 2 or sample["clear"] & 3 or
                any(sample[k] != history[1][k] for k in ("idle", "client", "arbiter", "clear", "counter"))):
            raise ValueError("unverified GBIF drain")
        if i >= 3 and (sample["ao_busy"] & (1 << 30) or not sample["gx_off"] & 1 or
                       any(sample[k] != history[2][k] for k in ("ao_busy", "gx_off", "rpmh"))):
            raise ValueError("unverified GX collapse")


def decode(data, fat=None):
    result = dict(status="incomplete", last=STAGES[0], metal=False, offscreen=False)
    if len(data) > LIMIT:
        raise ValueError("oversize journal")
    lines = data.split(b"\n")
    partial = bool(lines.pop())
    rows, expected, stage, step, rev = {}, ["boot"], 0, 0, 0
    traps = {}
    initial_pages = None
    replies = []
    cp = []
    drain = []
    for line in lines:
        kind, values = parse(line.decode("ascii"))
        if kind == "drain":
            event = values["event"]
            if (rev != 6 or not 1 <= stage <= 20 or values["stage"] != stage or
                    expected != ["step"] or not 1 <= event <= 5 or event != len(drain)+1 or
                    values["path"] > 2 or values["why"] >= len(DRAIN_ERRORS) or
                    (drain and (values["path"] != drain[0]["path"] or values["us"] < drain[-1]["us"] or
                                (drain[-1]["why"] and values["why"] != drain[-1]["why"])))):
                raise ValueError("invalid shutdown sequence")
            drain.append(dict(values, checkpoint=DRAIN_EVENTS[event-1]))
            continue
        if kind == "engine":
            event = values["event"]
            if (rev < 5 or drain or not 1 <= event <= 7 or values["stage"] != stage or
                    expected != ["step"] or len(replies) != 5 or
                    (event != 7 and (event != len(cp)+1 or stage != (17, 17, 18, 18, 19, 20)[event-1])) or
                    (event == 7 and (len(cp) < 2 or not 17 <= stage <= 20)) or
                    (cp and cp[-1]["event"] == 7)):
                raise ValueError("misplaced command processor sample")
            cp.append(dict(values, checkpoint=CP_EVENTS[event-1]))
            continue
        if kind == "reply":
            if rev == 6 and len(drain) != (2 if values["id"] == 33 else 0):
                raise ValueError("out-of-order shutdown reply")
            if rev < 4 or values["stage"] != stage or expected != ["step"]:
                raise ValueError("misplaced HFI response")
            replies.append(reply_detail(values, replies))
            continue
        if kind == "trap":
            bank = values["bank"]
            if (rev < 3 or not 8 <= stage <= 20 or values["stage"] != stage or
                    expected != ["step"] or bank not in (0, 1) or bank in traps):
                raise ValueError("unexpected MMU fault checkpoint")
            traps[bank] = fault_detail(values)
            continue
        # Reset release is preceded by an extra sync inside stage 9. Failures
        # before that sync can still reach the normal cleanup record.
        if kind == "armed" and rev >= 2 and stage == 9 and expected == ["step"] and kind not in rows and not traps:
            expected.insert(0, "armed")
        if not expected or expected.pop(0) != kind:
            raise ValueError("unexpected journal record")
        rows[kind] = values
        if kind == "boot":
            rev = values["rev"]
            if rev not in BOOT_TAGS:
                raise ValueError("unsupported revision")
            expected.append("step")
        elif kind == "pages" and stage == 9:
            initial_pages = values
        elif kind == "step":
            new = values["stage"]
            if rev == 6 and len(drain) != (5 if new >= 21 else 0):
                raise ValueError("missing shutdown evidence")
            step += 1
            if (values["step"] != step or not 1 <= new <= 22 or
                    (new <= 20 and new != stage+1) or
                    (new == 21 and not stage) or (new == 22 and stage != 20)):
                raise ValueError("invalid checkpoint sequence")
            stage = new
            if traps and stage != 21:
                raise ValueError("trial advanced after a context fault")
            if rev >= 2 and stage == 10 and "armed" not in rows:
                raise ValueError("missing GMU pre-release record")
            if stage <= 20:
                result["last"] = STAGES[stage]
            if stage == 1 or stage >= 21:
                expected.append("desktop")
            if rev >= 2 and stage in (6, 7, 21, 22):
                expected.append("clocks")
            if stage in (5, 7, 9, 21, 22):
                expected.extend(("votes", "power", "iommu", "route"))
            if rev >= 2 and stage >= 8:
                expected.extend(("micro", "queue"))
                if rev >= 3 and stage in (9, 21, 22):
                    expected.append("pages")
                if rev >= 4 and stage >= 17:
                    expected.append("render")
                if stage >= 21:
                    expected.append("fault")
            expected.extend(("shutdown", "result") if stage >= 21 else ("step",))
    boot = rows.pop("boot", {})
    session = boot.pop("session", 0)
    result["boot"] = boot
    result.update(rows)
    if rev >= 5:
        result["engine_history"] = cp
    if rev == 6:
        result.update(drain_history=drain, pixel_readback_verified=False,
                      drain_error=DRAIN_ERRORS[drain[-1]["why"]] if drain else None)
    if rev >= 4:
        result["replies"] = replies
        phase = rows.get("render", {}).get("phase", 0)
        if phase >= (len(RENDER_PHASES) if rev >= 5 else 13):
            raise ValueError("unknown offscreen checkpoint")
        result["render_phase"] = RENDER_PHASES[phase]
    if rev >= 3:
        result["context_faults"] = {("gmu" if k else "gfx"): v for k, v in traps.items()}
    if rev >= 2:
        fail = rows.get("power", {}).get("fail", 0)
        if fail:
            result["clock_failure"] = dict(register=hex(fail-1), name=CLOCK_REGISTERS.get(fail-1, "unknown"))
        if "micro" in rows:
            micro = rows["micro"]
            sub = micro["sub"]
            if sub >= len(MICRO):
                raise ValueError("unknown GMU checkpoint")
            result["gmu"] = dict(last=MICRO[sub], firmware_ready=(micro["boot_result"] & 511) == 256,
                                 hfi_ready=bool(micro["hfi_result"] & 1), started=bool(micro["ready"]))
        if "queue" in rows:
            reason = rows["queue"]["reason"]
            if reason >= len(REASONS):
                raise ValueError("unknown HFI reason")
            result["message_error"] = REASONS[reason]
    if fat is not None:
        slots, damaged = PROBE["slots"](fat)
        matches = [r for r in slots if r["session"] == session]
        result["efi"] = dict(damaged=len(damaged), records=len(slots))
        if slots:
            result["efi"]["latest_evidence"] = hex(slots[-1]["board"] >> 32)
        if not session:
            return result
        if len(matches) != 1 or (matches[0]["board"] >> 32) != boot["evidence"]:
            result["status"] = "efi-mismatch"
            return result
        if rev >= 5 and boot["evidence"] & 64 and (matches[0]["el"] != 2 or
                                                  matches[0]["board"] & 0xffffffff != 0x100ff):
            result["status"] = "efi-mismatch"
            return result
        result["efi"]["later_boot"] = matches[0] != slots[-1]
    if expected or partial:
        return result
    r, m, p, d = (rows[k] for k in ("result", "iommu", "power", "desktop"))
    if rev >= 3:
        fault = rows["fault"]
        combined = 0
        for bank, name in enumerate(("gfx", "gmu")):
            fsr = fault[name+"_fsr"]
            combined |= fsr & ~FSR_FORMAT
            if bool(fsr & ~FSR_FORMAT) != (bank in traps) or (bank in traps and (
                    traps[bank]["fsr"] != fsr or traps[bank]["syn"] != fault[name+"_syn"])):
                raise ValueError("fault journal mismatch")
        if m["fsr"] != combined:
            raise ValueError("incorrect fault summary")
    if r["stop"] != step-1 or r["pass"] != int(stage == 22):
        raise ValueError("inconsistent final checkpoint")
    if rev == 6:
        if drain[-1]["undo"] != rows["clocks"]["undo"]:
            raise ValueError("clock restore mismatch")
        if stage == 22 or (result["render_phase"] == "verified" and drain[0]["path"] == 1):
            verify_engine(cp, result)
            verify_pixels(rows["render"], r, rev, result["render_phase"])
            if cp[-1]["busy"] & ~1:
                raise ValueError("CP busy after readback")
            result["pixel_readback_verified"] = True
    if stage == 21:
        result["status"] = "stopped"
        return result
    slices = p["slices"]
    n = bin(slices).count("1")
    if rev >= 3 and (traps or initial_pages != R3_PAGES or rows["pages"] != R3_PAGES):
        raise ValueError("unverified page attributes")
    if rev == 6:
        verify_drain(drain, cp)
    elif rev == 5:
        verify_engine(cp, result)
    if rev >= 4:
        draw = rows["render"]
        if (len(replies) != 6 or replies[-1]["stage"] != 20 or any(x["reason"] for x in replies) or
                rows["step"]["hfi"] != replies[-1]["request"] or rows["step"]["ack"] != replies[-1]["raw"][0] or
                rows["step"]["error"] or rows["queue"]["echo"] != replies[-1]["echo"]):
            raise ValueError("missing or inconsistent HFI exchanges")
        if rev < 6:
            verify_pixels(draw, r, rev, result["render_phase"])
    if rev >= 2:
        c, a, u, q, f = (rows[k] for k in ("clocks", "armed", "micro", "queue", "fault"))
        if not (c["on"] == 0xfff and not c["undo"] and c["lock"] & 0x80000001 == 0x80000001
                and c["hub"] & 0x71f == 0x505 and c["gmu_cfg"] & 0x71f == 0x201
                and a["reset"] == 1 and a["table"] == 0x60804000 and a["fw"] == p["fw"] == 0x50020026
                and u["sub"] == 10 and u["armed"] == u["ready"] == 1
                and u["boot_result"] & 511 == 256 and u["hfi_result"] & 1 and not (u["ao"] & 0x29)
                and q["count"] == 6 and not q["reason"] and f["controls"] == 1
                and not ((f["gfx_fsr"] | f["gmu_fsr"]) & (~FSR_FORMAT if rev >= 3 else -1))):
            raise ValueError("unverified GMU startup")
    if not (session and boot["evidence"] & ~4 == BOOT_TAGS[rev] and
            boot["display"] == boot["args"] == d["cpu"] == 1 and d["frames"] and
            (boot["gmu"], boot["sqe"], boot["aqe"]) == (117596, 119828, 31940) and
            0 < slices <= 7 and p["chip"] == 0x44060000 + n*16 and
            p["gmem"] == n*5376*1024 and p["fw"] and not p["fail"] and
            rows["votes"]["phase"] == 5 and m["pages"] == 1103 and m["bind"] == 1 and
            not (m["reject"] | m["fsr"] | m["gfsr"] | r["cm3"] | r["cp"] |
                 (r["irq"] & ~1) | r["bad"]) and r["rptr"] == r["wptr"] == 277 and
            r["cookie"] == r["seen"] != 0 and r["restore"] == 1 and
            all(v == 1 for v in rows["shutdown"].values())):
        raise ValueError("unverified offscreen result")
    result.update(status="cp-fill-verified", offscreen=True)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("journal", type=Path, nargs="?")
    parser.add_argument("--efi", type=Path, help="SURFLOG/M66.BIN")
    args = parser.parse_args()
    if not args.efi and not args.journal:
        parser.error("supply a Data journal or an EFI record")
    try:
        raw = PROBE["read_file"](args.efi, len(PROBE["EMPTY"])) if args.efi else None
        print(json.dumps(decode(read_log(args.journal) if args.journal else b"", raw), indent=2))
    except (ValueError, OSError):
        parser.error("invalid or unreadable diagnostic data")
