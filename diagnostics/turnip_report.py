#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""What a start of the GPU left behind: its lines of the kernel's journal (drivers/gpu/GpuDriver.h, since 27.3-0.0.16), and the log of
SurfaceTurnip.app. Older journals are read by deprecated/gpu/diagnostics/gpu_report.py.

  turnip_report.py JOURNAL [LOG]

The journal is searched for its lines wherever they are in the file, so the file may be the journal as it is on the disk.
"""
import json
from pathlib import Path
import re
import sys

# turnip::Step (drivers/gpu/turnip/SurfaceTurnip.h): a line is written before its step touches anything.
STEPS = "idle tables microcode hardware attach ring engine init normal list switching clock core running stopped check discard".split()
IDLE, RUNNING, STOPPED, CHECK = (STEPS.index(name) for name in ("idle", "running", "stopped", "check"))
# turnip/RingChecks.h, CheckKind: each says what is new against the one before.
CHECKS = ("ring 0, nothing of a switch set up", "ring 0, GMEM save and restore on", "ring 0, list written and switching begun",
          "ring 1, behind the first switch", "ring 1, in a program's packets", "ring 0, behind a second switch",
          "ring 2, GMEM save and restore off", "ring 3, no register put back", "ring 0, as it is left",      # 27.3-0.0.18 only
          "ring 0, its registers written back", "ring 0, a program's packets, no switches")
# GpuTrial.h, turnipServe.
ENDS = {1: "the display's driver was stopped, or the system went to sleep", 2: "the rings failed or a job was overdue",
        3: "the GMU or an SMMU context reported a fault"}
MODES = {0: None, 1: "privileged", 2: "plain", 3: "ring"}
EASE_SIZES = ("under 25 %", "25-40", "40-55", "55-70", "70-85", "85-100", "100-120", "more")
EASE_ENDS = ("0-1", "1-2", "2-3", "3-4", "4-5", "5-6", "6-7", "7-8")
EASE_KINDS = (("ruled", "at the rule's clock"), ("eased", "at a lower one"), ("shared", "while programs have the GPU work"))
OFF_STATES = ("as ever, it stays on", "on trial, after %(us)d us", "in use, after %(us)d us", "given up for this start", "a rehearsal, it stays on")
OFF_WAITS = ("the clock", "a clock that could not be set", "the trial of the clock", "the trial of the rings", "the trial of the interrupt (four minutes on the first start of a version)", "a pause")
OFF_KINDS = ("a vote of the thread", "of the interrupt", "the fence", "a change of rings", "not of the part that goes off")
OFF_WHY = ("", "for there is no word on the disk", "for the machine ended the last time that it was on", "for its firmware refuses", "for its firmware did not answer", "for registers were not as before",
           "for the GPU had to be started anew", "for somebody came to a register without a vote", "for there was no pause in a minute in which the registers could be compared")
NEED_KINDS = (("full", "at the highest clock"), ("low", "at a lower one"), ("fullshared", "at the highest clock beside programs"), ("lowshared", "at a lower one beside programs"))
EASE_ROWS = (310, 410, 572, 760, 820, 915, 1070, 1185, 1350)
CLOCKS = (310, 410, 572, 760, 820, 915, 1070, 1185, 1350)      # MHz, GpuProtocol.h, Votes::points
WAITS = ("", "a frame for its commands", "a submission for a frame", "a frame for a buffer", "the panel", "WindowServer", "the GPU", "a record",
         "lending a buffer", "lending, for the GPU", "mapping a buffer")      # Stalls (drivers/gpu/Broker.h); older journals have the others
DECIMAL = "step at route now tables streams bits list pairs triplets phase rptr wptr early late unset".split()


def numbers(value):
    return [int(n) for n in value.split(",")] if "," in value else int(value)


def shares(names, counts):
    return ", ".join("%s %.1f %%" % (name, 100 * n / sum(counts)) for name, n in zip(names, counts) if n)


def journal(data):
    """The GPU's part of one start's journal."""
    text = data.decode("utf-8", "replace")
    found = dict(asked=None, steps=[], begun=[], checks=[], lost=[], desk=[], other=[], ease=[], off=[], flip=[], clock=[], long=[], waits=[], marks=[], pointer=None, line=None, late=[None, None], show=None, left=None, beats=[], core=[], said=[], verdict=None)
    # Of the governor, of whoever waited, and of the pointer beside the frames (the last line of it).
    found["marks"] = re.findall(r"M7 ((?:acd|adaptive|heat|ladder|rings) [^\n\0]*)", text)
    # The interrupt at the end of a job (LineTrial.h), and how late an end was noticed: while it was only listened to, and since it is relied on.
    if lines := re.findall(r"M7 line (why=[^\n\0]*)", text):
        found["line"] = {key: int(value, 16 if key in ("code", "read") else 10) for key, value in (part.split("=", 1) for part in lines[-1].split())}
        for how, rest in re.findall(r"M7 late how=(\d) ([^\n\0]*)", text):
            row = dict(part.split("=", 1) for part in rest.split())
            found["late"][int(how) - 1] = {key: [int(n) for n in value.split(",")] if key == "in" else int(value) for key, value in row.items()}
    if pointer := re.findall(r"M7 pace ([^\n\0]*)", text):
        found["pointer"] = pointer[-1]
    for row in re.findall(r"M7 stall n=(\d+) at=(\d+) kind=(\d+) who=\d+ us=(\d+) ", text):
        n, at, kind, us = map(int, row)
        found["waits"].append(dict(n=n, at=at, us=us, what=WAITS[kind] if kind < len(WAITS) else "kind %d" % kind))
    for line in re.findall(r"M7 (?:other|turnip) [^\n\0]*", text):
        kind, _, rest = line[3:].partition(" ")
        if kind == "other":
            fields = dict(part.split("=", 1) for part in rest.split())
            # 27.3-0.0.16 took the route when a note asked for it, and said how reading the note and using it up went.
            found["asked"] = dict(mode=MODES.get(int(fields["wanted"], 16)), **{long: int(fields[short], 16) for short, long in
                                  (("read", "note_error"), ("used", "used_error")) if short in fields})
        elif rest.startswith("core "):
            found["core"].append(rest[5:])
        elif rest.startswith("says "):
            found["said"].append(rest[5:])
        elif rest.startswith("rounds="):
            found["beats"].append({key: int(value) for key, value in (part.split("=", 1) for part in rest.split())})
        elif rest.startswith("check="):
            fields = dict(part.split("=", 1) for part in rest.split())
            row = {key: int(value, 10 if key in ("check", "wrong") else 16) for key, value in fields.items()}
            if row["check"] >= len(CHECKS):
                raise ValueError("a check this tool does not know")
            found["checks"].append(row)
        elif rest.startswith("left "):
            fields = dict(part.split("=", 1) for part in rest[5:].split())
            words = {key: [int(value, 16) for value in fields.pop(key).split(",") if value] for key in ("lock", "kept") if key in fields}      # since 27.3-0.0.19
            found["left"] = {key: int(value, 16 if key in ("at", "from", "to", "level") else 10) for key, value in fields.items()} | words
        elif rest.startswith("desk "):
            found["desk"].append({key: int(value) for key, value in (part.split("=", 1) for part in rest[5:].split())})
        elif rest.startswith("ease "):        # since 27.3-1.1.7: what each picture took of a refresh, and the lower clock for films (GpuEase.h)
            found["ease"].append({key: numbers(value) for key, value in (part.split("=", 1) for part in rest[5:].split())})
        elif rest.startswith("need "):        # since 27.3-1.1.10: the clock by need, with the pictures behind it
            found["ease"].append({key: numbers(value) for key, value in (part.split("=", 1) for part in rest[5:].split())})
        elif match := re.match(r"off unlike number=(\d+) state=(\d+):(.*)", rest):       # since 27.3-1.1.15: every register that was not as before the GPU went off
            found["off"].append(dict(unlike_number=int(match[1]), state=int(match[2]), registers=[tuple(int(word, 16) for word in row) for row in re.findall(r"(\d+):([0-9a-f]+) ([0-9a-f]+)>([0-9a-f]+)", match[3])]))
        elif rest.startswith("off "):         # since 27.3-1.1.10: a GPU that switches itself off (GpuOff.h)
            row = dict(part.split("=", 1) for part in rest[4:].split())
            found["off"].append({key: value if key == "note" else numbers(value) if key in ("passed", "wakein") else [int(word, 16) for word in value.split(",")] if key == "which" else int(value, 16 if key in ("refusedat", "unlikeat", "was", "is", "napwhy", "waits", "hungpower", "hungstate", "faultat") else 10)
                                 for key, value in row.items()})
        elif rest.startswith(("pictures ", "would ")) and found["ease"]:       # since 27.3-1.1.7 in lines of their own behind it
            name, _, parts = rest.partition(" ")
            row = {key: numbers(value) for key, value in (part.split("=", 1) for part in parts.split())}
            if name == "would":
                found["ease"][-1]["would"] = row
            elif row["kind"] < len(kinds := NEED_KINDS if "base" in found["ease"][-1] else EASE_KINDS):
                kind = kinds[row["kind"]][0]
                found["ease"][-1].update({kind: row["took"], "ends" + kind: row["ends"]})
        elif rest.startswith("other "):       # since 27.3-1.1.4: pictures of another size than the panel's
            found["other"].append({key: int(value, 10 if key in ("centred", "scaled", "refused") else 16) for key, value in (part.split("=", 1) for part in rest[6:].split())})
        elif rest.startswith("flip "):
            found["flip"].append({key: int(value) for key, value in (part.split("=", 1) for part in rest[5:].split())})
        elif rest.startswith("clock "):
            row = dict(part.split("=", 1) for part in rest[6:].split())
            found["clock"].append({key: [int(ms) for ms in value.split(",")] if key == "ms" else int(value, 16 if key == "gate" else 10) for key, value in row.items()})
        elif match := re.match(r"long n=(\d+) at=(\d+) us=(\d+) (.*)", rest):
            found["long"].append(dict(n=int(match[1]), at=int(match[2]), us=int(match[3]), who=match[4]))
        elif rest.startswith("show "):
            found["show"] = {key: int(value, 16 if key in ("code", "base") else 10) for key, value in (part.split("=", 1) for part in rest[5:].split())}
        elif rest.startswith("lost "):
            found["lost"].append(tuple(int(part.split("=", 1)[1], 16) for part in rest[5:].split()))
        elif rest.startswith("step="):
            fields = dict(part.split("=", 1) for part in rest.split())
            row = {key: int(value, 10 if key in DECIMAL else 16) for key, value in fields.items()}
            if row["step"] >= len(STEPS) or row["now"] >= len(STEPS):
                raise ValueError("a step the route does not have")
            found["steps"].append(row)
            if IDLE < row["step"] < STOPPED and STEPS[row["step"]] not in found["begun"]:
                found["begun"].append(STEPS[row["step"]])
        else:
            raise ValueError("a line of the route that this tool does not know: " + line[:60])
    asked, steps = found["asked"], found["steps"]
    ended = [row for row in steps if row["step"] == IDLE]
    stopped = [row for row in steps if row["step"] == STOPPED]
    if not asked or not asked["mode"]:
        found["verdict"] = "nothing of a start of the GPU is recorded"
    elif not steps:
        found["verdict"] = "the GPU was to start, and nothing of its steps is recorded"
    elif not ended:
        last = "check %d (%s)" % (steps[-1]["value"], CHECKS[steps[-1]["value"]]) if steps[-1]["step"] == CHECK else found["begun"][-1]
        found["verdict"] = "the journal ends during the step '%s': the machine stopped there, or the journal was not written again" % last
    elif ended[0]["value"]:
        row = ended[0]
        found["verdict"] = "the start failed in the step '%s' with %#x (detail %#x, read %#x)" % (STEPS[row["now"]], row["status"], row["detail"], row["read"])
    elif stopped:
        found["verdict"] = "started, and stopped later: " + ENDS.get(stopped[0]["value"], "for a reason this tool does not know (%d)" % stopped[0]["value"])
    else:
        found["verdict"] = "started, and ran to the end of the journal"
    if ended and not ended[0]["value"]:
        found["started_ms"] = ended[0]["at"]
    last = steps[-1] if steps else {}
    if "early" in last:
        # Registers that did not read as written: before the CP ran, once it did, and after a second write; then the first of them.
        found["unset"] = dict(early=last["early"], late=last["late"], left=last["unset"], pipe=last["first"] >> 16,
                              register=hex(last["first"] & 0xffff), read=hex(last["got"]))
        found["sync_error"] = last["sync"]
    return found


def log(text):
    """SurfaceTurnip.app's log: the runs in it, each with its cases and what the benchmark printed."""
    runs = []
    for line in text.split("\n"):
        if line.startswith("== SurfaceTurnip "):
            runs.append(dict(header=line[3:], asked=None, passed=[], failed=[], bench={}, ended={}, complete=False))
        elif not runs:
            continue
        elif line.startswith("== asked for route "):
            runs[-1]["asked"] = line[3:]
        elif line.startswith("== end"):
            runs[-1]["complete"] = True
        elif match := re.fullmatch(r"== (\S+) ended: (\w+) (-?\d+)", line):
            runs[-1]["ended"][match[1]] = (match[2], int(match[3]))
        elif match := re.match(r"(PASS|FAIL) (\S+)\s+([\d.]+) s\s*(.*)", line):
            runs[-1]["passed" if match[1] == "PASS" else "failed"].append((match[2], float(match[3]), match[4]))
        elif match := re.match(r"(.+?)\s{2,}([\d.]+) (us|ms)\s+([\d.]+)\s+([\d.]+)\s+n (\d+)$", line):
            runs[-1]["bench"][match[1]] = dict(median=float(match[2]), unit=match[3], low=float(match[4]), high=float(match[5]), samples=int(match[6]))
        elif line.startswith("FAIL "):
            runs[-1]["failed"].append((line[5:], 0.0, ""))
    return runs


def groups(cases):
    count = {}
    for name, _, _ in cases:
        count[name.split(".")[0]] = count.get(name.split(".")[0], 0) + 1
    return count


# turnip::HeedFault, and what the driver found when it asked for the line (GpuDriver.h, lineOn).
FAULTS = ("", "there is no such line", "the GPU's mask did not take", "it was raised without end", "jobs ended without it")
STEPS_US = ("0.05", "0.2", "0.5", "1", "2", "4")


def interrupt(line, late):
    """The interrupt at the end of a job, in words."""
    state = chr(line["state"]) if line["state"] else "?"
    yield "the GPU's interrupt: %s; its note says %s after %d bad ends; called %d times, %d for ends, %d for switches, %d for nothing; %d ends without it%s" % (
        ("not used", "listened to", "relied on")[line["heed"]], {"s": "being tried", "r": "relied on, not proven yet", "+": "works", "-": "not to be used", ".": "to be tried"}.get(state, state),
        line["ends"], line["calls"], line["told"], line["moves"], line["empty"], line["lost"],
        "" if not line["fault"] and not line["code"] else "; given up: %s (code %x, read %x)" % (FAULTS[line["fault"]] or "no line", line["code"], line["read"]))
    for how, row in zip(("by looking", "by the interrupt"), late):
        if row and row["count"]:
            parts = ["under %s ms: %d %%" % (step, round(100 * sum(row["in"][:i + 1]) / row["count"])) for i, step in enumerate(STEPS_US)]
            yield "  an end was noticed %s after %d us, %d at most, of %d; %s" % (how, row["mean"], row["most"], row["count"], ", ".join(parts))


def main(arguments):
    if not 1 <= len(arguments) <= 2:
        sys.exit(__doc__)
    found = journal(Path(arguments[0]).read_bytes())
    print(found["verdict"])
    print(json.dumps({key: found[key] for key in ("asked", "begun", "started_ms", "unset", "sync_error") if key in found}))
    for row in found["steps"]:
        print("  %-10s at %6d ms  value %x  status %x detail %x read %x  phase %d mode %x  rptr %d wptr %d busy %x fault %x" % (
            STEPS[row["step"]], row["at"], row["value"], row["status"], row["detail"], row["read"], row["phase"], row["mode"], row["rptr"], row["wptr"],
            row["busy"], row["fault"]))
    for row in found["checks"]:
        print("  check %d %-42s %s  fill %x low %x copy %x, %d words wrong%s" % (row["check"], CHECKS[row["check"]],
            "right" if not row["wrong"] and not row["status"] else "WRONG", row["fill"], row["low"], row["copy"], row["wrong"],
            ", ended with %x" % row["status"] if row["status"] else ""))
    for at, was, now in found["lost"]:
        print("  a switch changed %s%04x from %x to %x" % ("pipe %d, " % (at >> 16) if at >> 16 else "", at & 0xffff, was, now))
    if found["left"] and "lock" in found["left"]:
        left = found["left"]
        print("  left: %s, writes without memory are %s, a list of %d bytes (%d registers unreadable for the first one, %d with another value for the second), %d registers changed by a switch, the list begins %s" % (
            "all jobs on ring 0" if left["alone"] else "four rings", {None: "not said", 0: "a fault each", 1: "lost"}[left.get("loses")], left["list"], left["blind"], left["differs"], left["lost"], " ".join("%x" % word for word in left["lock"])))
        if "kept" in left:
            print("  the CP's microcode: started with %s; commands on the ring %s privilege in its record; the list of registers %s; the CP has %s it" % (
                ("no privilege", "the ring's own privilege", "all privileges")[left["privilege"]], "have" if left["level"] & 1 else "have NO",
                "is known to it (at %x)" % left["kept"][0] if left["kept"][0] else "is NOT known to it", "read" if left["lock"][2] else "NOT read"))
    elif found["left"]:
        print("  left: GMEM save and restore %(saves)d, a list of %(list)d bytes; %(changed)d registers changed by a switch, the first %(at)x from %(from)x to %(to)x" % found["left"])
    if found["beats"]:
        print("  %d looks at the core, the last: %s" % (len(found["beats"]), found["beats"][-1]))
    for row, before in zip(found["desk"], [None] + found["desk"]):
        print("  desktop: %(frames)d frames, %(mean)d us each, %(peak)d at most, %(slow)d over 16.7 ms; waits for the GPU %(wait)d us each, %(waitpeak)d at most, %(late)d given up; %(empty)d swaps without a picture" % row
              + (" (%d frames since the line before)" % (row["frames"] - before["frames"]) if before else ""))
    for row, before in zip(found["ease"], [None] + found["ease"]):
        for name, what in NEED_KINDS if "base" in row else EASE_KINDS:
            if name not in row:
                continue
            new, ends = ([n - (before[key][i] if before and key in before else 0) for i, n in enumerate(row.get(key, []))] for key in (name, "ends" + name))
            if sum(new):
                print("  %d pictures %s, the GPU worked for each of them %s of a refresh (%d us)%s" % (
                    sum(new), what, shares(EASE_SIZES, new), row["beat"], "; they ended before the panel's next step by " + shares(EASE_ENDS, ends) + " eighths of it" if sum(ends) else ""))
        if "base" in row:
            print("  the clock by need, %(wish)d %%: row %(row)d now, %(base)d for the pictures; they had less than the highest for %(lowms)d ms; it was asked for %(calls)d times and %(lifts)d times by a program's job after a rest, the row for the pictures went up %(raised)d times and down %(lowered)d; a change took the firmware %(vote)d us the last time, %(votemost)d at the most" % row)
            continue
        if row["wish"] or row["ms"]:
            print("  a lower clock for films, at most %(wish)d %% of their time: %(ms)d ms in all, down %(downs)d times, %(alarms)d alarms, %(steps)d steps; row %(row)d now, the neediest picture " % row + ("needs %(need)d %% of its time at the highest clock, and this one gives %(gives)d %% of that" if "gives" in row else "wants %(need)d MHz") % row + ", wait %(wait)d ms" % row
                  + (", %d pictures lost a step for it" % row["cost"] if "cost" in row else ""))
        if row.get("late") or row.get("long"):
            print("  shortly before their step at the rule's clock, since the start: %(late)d that had taken little of the GPU, so they came late, and %(long)d that had taken much" % row)
        if sum(row.get("would", {}).get("ms", [])):
            would = row["would"]
            print("  beside programs it would have been: %s; %d alarms" % (", ".join("%d MHz %d ms" % (mhz, ms) for mhz, ms in zip(EASE_ROWS, would["ms"]) if ms), would["alarms"]))
    for row in found["off"]:
        if "registers" in row:
            print("    not as before at comparison %d: %s" % (row["unlike_number"], ", ".join("%x%s was %x, is %x" % (reg, " of pipe %d" % pipe if pipe else "", was, now) for pipe, reg, was, now in row["registers"])))
            continue
        if "note" in row:
            print("  a GPU that may switch itself off, at %d ms: %s" % (row["at"], "not begun, " + OFF_WHY[row["why"]] if row["why"] else {
                "?": "it begins, " + ("for a dark display" if row["us"] == 2 else "after %d us without work" % row["us"]), "+": "ended in order", "-": "given up"}.get(row["note"], row["note"])))
            continue
        in_force = "in use, taken down as a whole while the display is dark" if row["us"] == 2 and row["state"] == 2 else OFF_STATES[row["state"]] % row
        print("  the GPU's own rest at %d ms: %s%s" % (row["at"], in_force, ", " + OFF_WHY[row["why"]] if row["why"] else ""))
        if row["seenms"]:
            print("    it was off %(entries)d times at a look, %(offms)d of %(seenms)d ms; %(wakes)d jobs found it off and waited %(each)d us each, %(wakemost)d at the most; held on %(holds)d times, %(held)d of them "
                  "from off, in %(longest)d us at the most; %(closed)d interrupts came too late" % dict(row, each=row["wakeus"] // max(row["wakes"], 1)))
        if row.get("naps"):
            print("    taken down %(naps)d times, %(napms)d ms in all; %(napdown)d us for the way down and %(napup)d us for the way up, at the most" % row)
            if row.get("napwhy"):
                print("    it went wrong there: %x" % row["napwhy"])
        if "restms" in row and row["wakes"]:
            print("    between the jobs it was off for %d ms in all (from their ends and beginnings); waits of jobs: %s; before %d of those of 500 us and more its firmware had been told something since the last job" % (row["restms"], ", ".join(
                  "%d %s" % (n, "under %d us" % to if to else "of 2000 us and more") for n, to in zip(row["wakein"], (150, 200, 250, 300, 500, 1000, 2000, 0)) if n), row["talked"]))
        if row.get("waits"):
            print("    what was asked for waits for " + ", ".join(what for bit, what in enumerate(OFF_WAITS) if row["waits"] >> bit & 1))
        if sum(row.get("passed", [])):
            print("    registers, by what let them through: " + ", ".join("%s %d" % pair for pair in zip(OFF_KINDS, row["passed"])))
        if row.get("compares") or row.get("spoilt"):
            print("    compared %d times, %d times not as before; %d times a job came into it" % (row["compares"], row["unequal"], row.get("spoilt", 0)) + ("; %d of them right after the display had been dark" % row["relit"] if row.get("relit") else ""))
        if row.get("faults"):
            print("    %d page faults while it may go off, the last at %x" % (row["faults"], row["faultat"]))
        if row.get("hungus"):
            print("    it had to be started anew, with %d us; at that moment it was %s (%x, %x)" % (row["hungus"], "off" if row["hungpower"] & 3 else "on", row["hungpower"], row["hungstate"]))
        if row["refused"]:
            print("    %d ACCESSES WITHOUT A VOTE, the last a %s of %x" % (row["refused"], "write" if row["refusedat"] >> 31 else "read", row["refusedat"] & 0x7fffffff))
        if row["unlike"]:
            print("    %d registers were not as before, the first %x of pipe %d: %x, now %x%s" % (row["unlike"], row["unlikeat"] & 0xffff, row["unlikeat"] >> 16, row["was"], row["is"],
                  "; of those compared, number " + ", ".join(str(n) for n in range(96) if row["which"][n // 32] >> n % 32 & 1) if "which" in row else ""))
    for row in found["other"][-1:]:
        print("  pictures of another size than the panel's: %d shown in its middle, %d scaled, %d not shown; the last %d x %d, format %s, for the system at %d, %d" % (
              row["centred"], row.get("scaled", 0), row["refused"], row["size"] >> 16, row["size"] & 65535, row["format"].to_bytes(4, "big").decode("latin-1") if row["format"] >> 24 > 31 else hex(row["format"]),
              row["told"] >> 16, row["told"] & 65535))
    if found["show"]:
        print("  the display's own pictures: %s at %d ms (code %x, at %x)" % ({1: "not used", 2: "in use"}.get(found["show"]["open"], "?"), found["show"]["at"],
              found["show"]["code"], found["show"]["base"]))
    for row, before in zip(found["flip"], [None] + found["flip"]):
        print("  flips: %(taken)d frames taken, %(shown)d shown, a copy %(copy)d us with the drawing before it, a swap %(swap)d us; %(held)d us held for the panel, %(heldmost)d at most; "
              "%(deferred)d waited their turn, %(fallback)d refused, %(unqueued)d copied by the CPU, %(moves)d moves of the pointer; off %(off)d, on again %(again)d, lost %(lost)d error %(error)d" % row
              + (" (%d shown since the line before)" % (row["shown"] - before["shown"]) if before else ""))
    for row in found["clock"]:
        spent = ", ".join("%d MHz %.1f s" % (mhz, ms / 1000) for mhz, ms in zip(CLOCKS, row["ms"]) if ms)
        gate = "" if "gate" not in row else "; clock gating %s; at the row being tried %.1f s of work, %.1f s of it without a pause" % (
            {0x80000001: "on"}.get(row["gate"], "NOT ON, %x" % row["gate"]), row["proof"] / 1000, row["full"] / 1000)      # since 27.3-0.0.23
        print("  clock: now %d MHz, at most %d%s; %.1f C, hottest %.1f; %d votes, %d refused; the GPU had work for %.1f s; %s%s" % (CLOCKS[row["level"] - 1],
              CLOCKS[row["most"] - 1], " (being tried)" if row["trying"] else "", row["heat"] / 10, row["hottest"] / 10, row["votes"], row["fails"], row["busy"] / 1000, spent, gate)
              + {1: "; to save power", 2: "; for performance"}.get(row.get("mode"), ""))      # debug.surface_mode
    if found["line"]:
        for text in interrupt(found["line"], found["late"]):
            print("  " + text)
    for line in found["marks"]:
        print("  " + line)
    for row in found["waits"]:
        print("  waited %.1f ms for %s, at %d ms" % (row["us"] / 1000, row["what"], row["at"] // 1000))
    for row in found["long"]:
        print("  a frame took %.1f ms, noticed at %d ms: %s" % (row["us"] / 1000, row["at"] // 1000, row["who"]))
    for line in found["said"] + found["core"][-12:]:
        print("  | " + line)
    if len(arguments) == 2:
        for run in log(Path(arguments[1]).read_text(errors="replace")):
            print(run["header"])
            if run["asked"]:
                print("  " + run["asked"])
            if run["passed"] or run["failed"]:
                print("  %d passed, %d failed%s" % (len(run["passed"]), len(run["failed"]), "" if run["complete"] else "; the run did not come to its end"))
                print("  failed by group: %s" % json.dumps(groups(run["failed"]), sort_keys=True))
                for name, seconds, why in run["failed"][:60]:
                    print("    %-34s %5.1f s  %s" % (name, seconds, why[:150]))
            for name, row in run["bench"].items():
                print("  %-52s %10.2f %s  (%.2f to %.2f, %d)" % (name, row["median"], row["unit"], row["low"], row["high"], row["samples"]))


if __name__ == "__main__":
    main(sys.argv[1:])
