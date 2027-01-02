#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The scheduler's call of drivers/cpu/IdleClock.h in the kernel that the Surface gets, in the emulator with twelve processors (tests/system/run_internal.py).

On 27.3-1.1.14 the first "debug.surface_idle_clock=1" ended the machine. The host's model had taken a call to another core that the kernel does not take, so this has the kernel itself:
SurfaceCPU.cpp as it is, listen(), changed(), idles(), load() and fall() of it, and only run() is another one (TRIAL), which has no power processor and gives the words of the clock ordinary
memory. Forty times it begins and ends; programs start meanwhile, and eight threads look at each wake whether their core counts as one with work.

  COLLECTION="tests/cpu/call_trial.py good" bash scripts/release/virt.sh DIR IDS    the start files; "null" has the mistake of 27.3-1.1.14 in it
  call_trial.py run WORK good|null                                                  good: it gets through. null: the kernel has to stop at it, or this test is worth nothing."""
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
ROUNDS = 40
TRIAL = r"""
#include <IOKit/IOBufferMemoryDescriptor.h>
static volatile bool trialOver;
static volatile unsigned trialLooks, trialAstray, trialDeaf, trialLeft, trialIdle;

// A thread that runs sees its own core among those with work, whatever goes on meanwhile.
void SurfaceCPU::trialThread()
{
    for (unsigned x = 1; !trialOver; x = x * 5 + 1) {
        IOSleep(1 + x % 7);
        const Still still;
        const unsigned i = unsigned(ml_get_cpu_number_local());
        __atomic_fetch_add(&trialLooks, 1u, __ATOMIC_RELAXED);
        if (__atomic_load_n(&drop.open, __ATOMIC_SEQ_CST) && !(__atomic_load_n(&drop.group[i / 6].working, __ATOMIC_SEQ_CST) >> i % 6 & 1)) __atomic_fetch_add(&trialAstray, 1u, __ATOMIC_RELAXED);
    }
    __atomic_fetch_sub(&trialLeft, 1u, __ATOMIC_RELEASE);
}

void SurfaceCPU::callTrial()
{
    uint64_t hz;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(hz));
    timer = unsigned(hz);
    count = unsigned(ml_get_cpu_count());
    while (surface6::uptimeMs() < 15000) IOSleep(100);
    for (unsigned n = 0; n < clusters; ++n) {
        auto *m = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, kIODirectionInOut, page_size, page_size);
        auto &w = n ? second : io.mailbox;
        if (!m || count != cores) { IOLog("Surface call trial: END why=1 cores=%u\n", count); return; }
        w.data = static_cast<volatile uint8_t *>(m->getBytesNoCopy());
        drop.io.page[n] = &w;
        drop.io.ring[n] = 1;
        direct[n] = governed[n] = true;
        static const unsigned mhz[] = {355, 902, 2208, 3417};
        of[n].count = governor[n].count = 4;
        for (unsigned i = 0; i < 4; ++i) { of[n].level[i] = 10 + i; governor[n].mhz[i] = mhz[i]; }
    }
    trialLeft = 8;
    for (unsigned i = 0; i < 8; ++i) if (!surface6::launch<SurfaceCPU, &SurfaceCPU::trialThread>(this)) --trialLeft;
    IOLog("Surface call trial: BEGIN at=%u threads=%u\n", surface6::uptimeMs(), trialLeft);
    unsigned busy[clusters], together[clusters], bad = 0, heard = 0, lazy = 0, why = 0, behindRounds = 0, behindSome = 0, behindMuch = 0, behindParts = 0;
    (void)load(busy, together);
    for (unsigned round = 0; round < ROUNDS && !why; ++round) {
        __atomic_store_n(&idleWanted, 1, __ATOMIC_RELAXED);
        __atomic_store_n(&utilityWanted, round & 1 ? 2400 : 0, __ATOMIC_RELAXED);
        __atomic_store_n(&backWanted, round & 1 ? 1500 : 0, __ATOMIC_RELAXED);      // and in every other round what is in the background is told apart (BackWork.h)
        uint64_t back[2] = {}, all[2] = {};
        unsigned work[clusters] = {}, looked = 0;
        // From the twentieth round on as beside a film on the Surface: the first group gets no work.
        if (round == ROUNDS / 2) pick.rest(surface6::CorePick::Slower);
        const unsigned before[clusters] = {drop.group[0].falls, drop.group[1].falls};
        for (unsigned k = 0; k < 50 && !drop.why; ++k) {
            IOSleep(8);
            (void)load(busy, together);
            ++looked;
            for (unsigned n = 0; n < clusters; ++n) work[n] += together[n];
            for (unsigned n = 0; n < clusters; ++n) (void)set(n, 2 + (round + k) % 2);
            fall(busy);
            if (k < 2 || k == 49) for (unsigned i = 0; i < count; ++i) {       // from the second look to the last: both accounts of each core, the kernel's own and ours
                uint64_t used[32], idle = 0;
                const uint64_t now = mach_absolute_time();
                recount_processor_usage(static_cast<uint8_t *>(processor_array[i]) + recountAt, used, &idle);
                const uint64_t mine = this->back.time(i, drop.round, surface6::BackWork::Behind, now) + this->back.time(i, drop.round, surface6::BackWork::Utility, now);
                if (k == 1) { back[0] -= mine; all[0] -= now - idle; }
                else if (k == 49) { back[0] += mine; all[0] += now - idle; }
            }
        }
        why = drop.why;
        heard += (listening & Idle) && !(listening & Back) == !(round & 1);
        // What threads in the background had is some of the cores' time in this system, which is starting its services, and never more than all of it (and the two clocks' difference).
        if (round & 1) { ++behindRounds; behindSome += back[0] > 0 && back[0] < 1ull << 62; behindMuch += back[0] > all[0] + timer / 100 && back[0] < 1ull << 62; behindParts += unsigned(back[0] * 100 / (all[0] | 1)); }
        // Each core says for itself whether it has no thread, and that has to be what it has told.
        struct Ask { SurfaceCPU *self; volatile unsigned done; } ask{this, 0};
        for (unsigned i = 0; i < count; ++i) {
            ask.done = 0;
            const bool on = ml_set_interrupts_enabled(false);
            const bool sent = unsigned(ml_get_cpu_number_local()) != i && cpu_xcall(int(i), [](void *p) {
                auto &a = *static_cast<Ask *>(p);
                const unsigned here = unsigned(ml_get_cpu_number_local());
                if (idles(here)) __atomic_fetch_add(&trialIdle, 1u, __ATOMIC_RELAXED);
                if (idles(here) && !(a.self->drop.core[here].said & 1)) __atomic_fetch_add(&trialDeaf, 1u, __ATOMIC_RELAXED);
                __atomic_store_n(&a.done, 1u, __ATOMIC_RELEASE);
            }, &ask) == KERN_SUCCESS;
            ml_set_interrupts_enabled(on);
            while (sent && !__atomic_load_n(&ask.done, __ATOMIC_ACQUIRE)) IOSleep(1);
        }
        __atomic_store_n(&idleWanted, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&backWanted, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&utilityWanted, 0, __ATOMIC_RELAXED);
        fall(busy);
        bad += listening || !drop.empty();
        for (unsigned n = 0; n < clusters; ++n) bad += (n ? second : io.mailbox).get(surface6::FastChannel::level) != drop.group[n].target;
        // WORK: percent of one core that the group's cores did together on the average. A group that had next to none has to have fallen.
        for (unsigned n = 0; n < clusters; ++n) { work[n] /= looked; lazy += work[n] < 30 && drop.group[n].falls == before[n]; }
        IOLog("Surface call trial: round=%u falls=%u+%u work=%u+%u repaired=%u+%u why=%u idle=%u working=%x+%x\n", round, drop.group[0].falls - before[0], drop.group[1].falls - before[1], work[0], work[1],
              drop.group[0].repaired, drop.group[1].repaired, drop.why, trialIdle, drop.group[0].working, drop.group[1].working);
        trialIdle = 0;
    }
    for (unsigned i = 0; i < count; i += 6) IOLog("Surface call trial: cores from=%u said=%u:%u,%u:%u,%u:%u,%u:%u,%u:%u,%u:%u longest=%u asked=%u\n", i, drop.core[i].rests, drop.core[i].works, drop.core[i + 1].rests,
        drop.core[i + 1].works, drop.core[i + 2].rests, drop.core[i + 2].works, drop.core[i + 3].rests, drop.core[i + 3].works, drop.core[i + 4].rests, drop.core[i + 4].works, drop.core[i + 5].rests,
        drop.core[i + 5].works, drop.us(drop.group[i / 6].longest), asked);
    trialOver = true;
    while (__atomic_load_n(&trialLeft, __ATOMIC_ACQUIRE)) IOSleep(1);
    IOLog("Surface call trial: END why=%u heard=%u bad=%u looks=%u astray=%u deaf=%u lazy=%u much=%u some=%u part=%u falls=%u+%u repaired=%u+%u\n", why, heard, bad, trialLooks, trialAstray, trialDeaf, lazy, behindMuch, behindSome, behindParts / behindRounds, drop.group[0].falls, drop.group[1].falls,
          drop.group[0].repaired, drop.group[1].repaired);
}
""".replace("ROUNDS", str(ROUNDS))


def changed(text, pairs):
    for a, b in pairs:
        if text.count(a) != 1:
            raise ValueError(f"{text.count(a)} times in the source: {a}")
        text = text.replace(a, b)
    return text


def driver(how):
    """SurfaceCPU.cpp with another run()."""
    call = "}, this) == KERN_SUCCESS;"
    return changed((ROOT / "drivers/cpu/SurfaceCPU.cpp").read_text(), [
        ("#if M5_PORT != 3\n#error \"The tablet's drivers require the physical URS0 desktop\"\n#endif\n", ""),
        ("    void run();\n", "    void run();\n    void callTrial();\n    void trialThread();\n"),
        ("if (!surface6::Evidence::wanted() || !IOService::start(provider)) return false;", "if (!IOService::start(provider)) return false;"),
        ("surface6::launch<SurfaceCPU, &SurfaceCPU::run>(this)", "surface6::launch<SurfaceCPU, &SurfaceCPU::callTrial>(this)"),
        (call, call if how == "good" else "}, nullptr) == KERN_SUCCESS;")]) + TRIAL


def collection():
    """kernel/collection.py with one driver more for the emulator."""
    return changed((ROOT / "kernel/collection.py").read_text(), [
        ('VIRT = ("SurfaceNVMe", "SurfaceOff")', 'VIRT = ("SurfaceNVMe", "SurfaceOff", "SurfaceCPU")'),
        ('"SurfaceCPU": "drivers/cpu/SurfaceCPU.cpp"', '"SurfaceCPU": "drivers/cpu/CallTrial.cpp"'),
        ('"SurfaceNVMe": "IOBSD"', '"SurfaceNVMe": "IOBSD", "SurfaceCPU": "IOBSD"')])


def build(how, argv):
    """In the container."""
    path, source = ROOT / "kernel/collection.py", collection()
    (ROOT / "drivers/cpu/CallTrial.cpp").write_text(driver(how))
    sys.argv = [str(path), *argv]
    sys.path.insert(0, str(path.parent))
    exec(compile(source, str(path), "exec"), {"__name__": "__main__", "__file__": str(path)})


class Watch:
    """Until the driver has said END, or the kernel has stopped."""
    def __init__(self, file):
        self.file, self.panic, self.end = file, None, None

    def observe(self, request, monitor, read, log, symbols, deadline, sample):
        from kc_guest import console
        import run_internal
        last = b""
        while time.monotonic() < deadline:
            if read("_debugger_panic_str", 8):
                time.sleep(25)                      # it writes its last words
                request("stop")
                self.panic = run_internal.crashed(read, monitor, self.file)
                return True
            try:
                text = console(read, monitor)
                self.file.write_bytes(text)
                lines = re.findall(rb"Surface call trial: [^\n]*", text)
                if lines and lines[-1] != last:
                    last = lines[-1]
                    print(" ", last.decode(), flush=True)
                if last.startswith(b"Surface call trial: END"):
                    self.end = last.decode()
                    return True
            except (ValueError, RuntimeError):
                pass
            time.sleep(3)
        return False


def run(work, how):
    import contextlib, io, json
    sys.path[:0] = [str(ROOT / "tests/system"), str(ROOT / "kernel"), str(ROOT / "tests/kernel")]
    import run_internal as r
    facts, disk = json.loads((work / "facts.json").read_text()), work / f"call-{how}"
    shutil.rmtree(disk, ignore_errors=True)
    disk.mkdir(mode=0o700)
    watch = Watch(work / f"call-{how}-console.log")
    try:
        sp.run(["/bin/cp", "-c", work / "nvme.img", disk], check=True)
        shutil.copyfile(r.FIRMWARE / "edk2-aarch64-vars.fd", disk / "vars.fd")
        r.boot_part(disk / "nvme.img", *facts["ours"][0])
        with r.data_volume(disk / "nvme.img") as data:
            r.service(data, "sleep 100000")             # what an earlier test left there may switch the machine off
        with r.emptied(disk / "nvme.img", 2048):
            r.whole_system(disk, "call", False, watch, 1500, more=("-no-reboot",))
        known, text = r.last_words.words(io.BytesIO(r.partition(disk / "nvme.img", *facts["ours"][0])))
    finally:
        with contextlib.suppress(FileNotFoundError):
            shutil.copyfile(disk / "call.log", work / f"call-{how}.log")
        shutil.rmtree(disk, ignore_errors=True)
    if watch.panic:
        print(watch.panic[:1800], "\n== the record on the start partition:", known, text[max(text.find("panic("), 0):][:300], flush=True)
    if how == "null":
        assert watch.panic and "cannot have null func/param" in watch.panic, "the kernel took the mistake"
        print("PASS the kernel stops at the mistake of 27.3-1.1.14")
        return
    assert watch.end, "the kernel has stopped"
    said = dict(re.findall(r"(\w+)=([\d+]+)", watch.end))
    assert said["why"] == said["bad"] == said["astray"] == said["deaf"] == said["lazy"] == said["much"] == "0" and int(said["some"]) > ROUNDS // 4 and 0 < int(said["part"]) < 100 and int(said["heard"]) == ROUNDS and int(said["looks"]) > 1000, watch.end
    # While the system starts its services the groups hardly ever rest; how often depends on the emulator's pace. LAZY says that none rested and kept its clock.
    first, second = map(int, said["falls"].split("+"))
    assert first and second > ROUNDS, "the clock did not fall"
    # From the middle on the first group gets no work at all, as beside a film on the Surface. Its cores change no thread any more, so each of them says that it has no work only because it is asked, and
    # the clock has to fall all the same. (27.3-1.1.15 never let it fall beside a film, and this was one of the two reasons there could be.)
    lines = re.findall(r"round=(\d+) falls=(\d+)\+\d+ .*?idle=(\d+) working=([0-9a-f]+)\+", (work / f"call-{how}-console.log").read_bytes().replace(b"\0", b"").decode("latin1"))
    later = [line for line in lines if int(line[0]) > ROUNDS // 2]
    assert len(later) > ROUNDS // 4 and all(int(falls) and int(idle) >= 5 and working == "0" for _, falls, idle, working in later), later
    print(" ", *map(" ".join, re.findall(r"round=\d+ (falls=\S+ work=\S+) .*?(idle=\d+ working=\S+)", (work / f"call-{how}-console.log").read_bytes().replace(b"\0", b"").decode("latin1"))), sep="; ")
    print("PASS the scheduler's call in the real kernel, begun and ended", ROUNDS, "times")


if __name__ == "__main__":
    if sys.argv[1] in ("good", "null"):
        build(sys.argv[1], sys.argv[2:])
    elif sys.argv[1] == "run" and sys.argv[3] in ("good", "null"):
        run(Path(sys.argv[2]).resolve(), sys.argv[3])
    else:
        sys.exit(__doc__)
