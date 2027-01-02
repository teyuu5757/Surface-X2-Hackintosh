// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.0.4, Surface 2076 only. The CPU's clocks by load, temperature and power.
// CpuScale.h decides, Scmi.h asks the power processor for the level; the voltage of a
// level is the firmware's. 27.3-0.0.3 measured only, and by a wrong message number
// held the first cluster at 354 MHz (Scmi.h).
//
// Nothing is governed before it has been shown to work: the table has to make
// sense, and on each cluster three levels are set, read back and measured on the
// cores. A cluster where one does not fit gets the level of the boot back and is
// left alone. The step is on the disk before it is taken, "ok" once the clocks
// have been governed for a minute, or if the system goes down in order before that
// (27.3-1.1.5, TrialNote.h). A start that finds another word knows that the last
// one broke off there. It tries once more, with a 2 behind its words, for what ends
// a machine in its first minute need not be this (27.3-1.1.4 found a restart). If it
// breaks off again, the power processor is left alone for good, and with "fast2",
// which is the second cluster's way (Scmi.h, FastChannel), that cluster only:
// "nofast". surface-cpu=0 leaves all of it alone, too.
#include <IOKit/IOLib.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IOService.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <arm/machine_routines.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include "../../platform/DataNote.h"
#include "../../platform/Evidence.h"
#include "../../platform/InputSign.h"
#include "../../platform/Timeline.h"
#include "../../platform/TrialNote.h"
#include "../../platform/Version.h"
#include "../../platform/Window.h"
#include "CorePick.h"
#include "CpuScale.h"
#include "BackWork.h"
#include "ClockNote.h"
#include "HeatNote.h"
#include "IdleClock.h"
#include "MemoryClock.h"
#include "ProcessorCache.h"
#include "QuietNote.h"
#include "Scmi.h"
#include "UnusedParts.h"

#if M5_PORT != 3
#error "The tablet's drivers require the physical URS0 desktop"
#endif

// The kernel's own account of each core (osfmk/kern/recount.c). Its processor
// structure is private: RECOUNT is where processor_cpu_load_info() of this
// kernel finds the account, checked against the binary by tests/cpu/test_cpu.py.
extern "C" {
void recount_processor_usage(void *account, void *usage, uint64_t *idle);
extern void *processor_array[];
// Of the kernel's core (kernel/patches/surface-desktop/0031): a bit for each core whose clock is low, and for each that has worked for 3 ms since its rest.
extern volatile uint32_t surface_clock_slow, surface_clock_wanted;
}
static constexpr unsigned recountAt = 0x5b8;

class SurfaceCPU : public IOService {
    OSDeclareDefaultStructors(SurfaceCPU)
public:
    bool start(IOService *provider) override;
    void run();
    static IOReturn woken(void *self, void *, UInt32 message, IOService *, void *, vm_size_t);
    static int seen(struct sysctl_oid *, void *, int, struct sysctl_req *req);
private:
    using Scmi = surface6::Scmi;
    static constexpr unsigned cores = 12, clusters = Scmi::domains, tries = 4, rounds = 4000;
    static constexpr const char *note = "surface-cpu-" SURFACE_VERSION ".txt", *cacheNote = "surface-cpu-cache-" SURFACE_VERSION ".txt", *firstNote = "surface-cpu-first-" SURFACE_VERSION ".txt";
    enum State : unsigned { Waits, NoVolume, Skipped, Read, Clocked, Stopped, Governs, Off };
    // Why it stopped, after the reasons of Scmi::Why.
    enum : unsigned { BadTable = 16, WrongClock, NoGain, BadAccount, NoCore, BadPlace, NotSet };
    struct Work { uint64_t ticks; uint32_t place, done; };
    struct Channel {
        surface6::Window memory, mailbox;
        unsigned get(unsigned at) const { return memory.get(at); }
        void set(unsigned at, unsigned v) { memory.set(at, v); }
        void ring()
        {
            __asm__ volatile("dsb sy" ::: "memory");
            mailbox.set(Scmi::doorbell, 0);
        }
        static void pause(unsigned n) { if (n < 50) IODelay(10); else IOSleep(1); }
    };
    struct Heat { surface6::Window tm, rom; };
    // Of one cluster while it is governed, since the last record.
    struct Tally { unsigned busy, together, samples, ms[4]; };
    // Since when the work of the cores is counted: the regular looks have one, and the second look at a doubt by need another, so that it takes nothing away from them.
    struct Account { uint64_t looked, window, idle[cores], back[cores][surface6::BackWork::Kinds]; };
    // The two words of each group that set its level without a message, for IdleClock.h: also from the scheduler's call, so nothing else is done here.
    struct Bells {
        surface6::Window *page[clusters];
        uint32_t ring[clusters];
        void write(unsigned n, unsigned name)
        {
            page[n]->set(surface6::FastChannel::level, name);
            __asm__ volatile("dmb oshst" ::: "memory");
            page[n]->set(surface6::FastChannel::bell, ring[n]);
        }
        static void relax() { __asm__ volatile("yield"); }
        static void between(unsigned) {}
    };
    // What has to be done with interrupts off on this core.
    struct Still {
        const bool on = ml_set_interrupts_enabled(false);
        ~Still() { (void)ml_set_interrupts_enabled(on); }
    };
    static void measure(void *);
    bool mark(const char *step);
    bool dare(const char *step);
    unsigned ask(Scmi::Ask what, const uint32_t *send, unsigned n);
    unsigned current(unsigned n);
    unsigned set(unsigned n, unsigned place);
    void fuse();
    bool levels();
    bool measureAll(unsigned from, unsigned to);
    bool clock();
    unsigned prove(unsigned n);
    void limits(unsigned n);
    bool fast(unsigned n);
    void remember();
    bool load(unsigned (&busy)[clusters], unsigned (&together)[clusters]) { return load(busy, together, regular); }
    bool load(unsigned (&busy)[clusters], unsigned (&together)[clusters], Account &a);
    // 27.3-1.1.14 (IdleClock.h). CHANGED is the scheduler's call, at every change of a thread; LISTEN begins and ends it.
    static void changed(perfcontrol_event event, uint32_t cpu, uint64_t now, uint32_t flags, struct perfcontrol_thread_data *off, struct perfcontrol_thread_data *on, struct perfcontrol_cpu_counters *,
                        uint64_t *);
    static void updated(perfcontrol_event event, uint32_t cpu, uint64_t now, uint32_t flags, struct perfcontrol_thread_data *on, uint64_t *);
    static bool idles(unsigned cpu);
    bool askCore(unsigned i);
    void listen(unsigned to);
    void fall(unsigned (&busy)[clusters]);
    void firstStep(unsigned to);
    unsigned firstWrite(unsigned place, const char *word);
    bool lookAgain(unsigned which, unsigned (&busy)[clusters], unsigned (&together)[clusters]);
    unsigned govern();
    void turn(unsigned mode, bool again = false);
    void arrange(unsigned who, unsigned mode, bool again = false);
    bool calmly(uint32_t asked, bool busy, unsigned now, bool whole = false);
    void clearUnused();
    void record(unsigned n);
    void moved(unsigned n);
    void moves();
    bool seldom() const { return shared && surface6::Shared::read(shared->seldom); }       // the journal wants lines that come again and again less often
    static uint64_t identity(unsigned n);
    void features();
    uint32_t nap(unsigned ms);
    void watch();
    static constexpr uint32_t coresOf(unsigned n) { return ((1u << cores / clusters) - 1) << n * (cores / clusters); }     // the cores of a cluster
    unsigned quicks;            // how often a core has asked for a higher clock
    unsigned programs;          // how often the start of one gave it the highest level
    unsigned doubts, sures;     // with a lower floor: how often a cluster was looked at once more, and how often that gave it the highest level
    void tell(unsigned state, unsigned why);
    void domain(unsigned n);
    surface6::PlatformClient log{};
    surface6::Shared *shared;
    Channel io{};
    surface6::Window second{};              // the second cluster's mailbox
    surface6::FastChannel channel{}, firstChannel{};
    surface6::IdleClock<Bells> drop{};
    unsigned rested, restedBefore;       // a bit for each core that has worked less than a hundredth of the time at the last regular look, and at the one before
    unsigned words[cores], mute, muteBefore;     // how often each core had said something at the last look; who has said nothing since the one before, and the same a look earlier
    unsigned asked;                      // how often one of them was asked again, for it counted as one with work
    enum Uses : unsigned { Idle = 1, Back = 2 };     // what the scheduler is listened to for: the clock of cores without work, and what threads in the background do
    surface6::BackWork back{};
    unsigned behind[clusters][surface6::BackWork::Kinds];   // percent that the core with the most work of each kind had of it at the last regular look
    static unsigned asks(unsigned kind);
    unsigned listening, heardFor;           // USES; HEARDFOR: the same for the call itself
    bool cached;                         // CACHED: the share of the system cache is ours to look after
    unsigned asleep;                     // the system is going to sleep
    unsigned firstWhy;                   // why the first group's way was given up, 0: not
    static inline SurfaceCPU *told;      // who hears of the changes
    unsigned silent;                     // a bit for each core that has been asked for its clock and has not answered yet
    bool lost[clusters];                 // the last message about the level has failed, and it may be another one than governor[].at: the next look sets it, whatever it is
    bool direct[clusters], governed[clusters], known, noFast, again;      // AGAIN: the last start broke off in a step, for the first time
    surface6::TrialNoteOf<surface6::DataNote> trial{};
    Scmi::Answer answer{};
    surface6::CpuDomain of[clusters]{};
    surface6::CpuGovernor governor[clusters]{};
    surface6::PowerLimit power{};
    surface6::FrameWatch frames{};
    surface6::DiskWatch disk{};
    surface6::MemoryClock memory{};         // 27.3-0.7.5
    surface6::ProcessorCache cache{};    // 27.3-1.0.19
    unsigned slept;                      // the system has, and nobody has looked yet
    surface6::CorePick pick{};           // 27.3-0.7.6
    surface6::CpuQuiet quiet{};          // 27.3-1.1.11
    uint32_t kept, gone;                 // who has asked during a second look, and since the last regular one
    unsigned crowded, doing;             // of the last look: the work of the fuller group in percent of a core, and that of all cores in MHz
    Heat heat[clusters]{};
    int celsius[clusters]{};
    Tally tally[clusters]{};
    Work work[cores]{};
    Account regular{}, again_{};
    uint64_t usage[32]{};
    unsigned step, waited, version, attributes, bin, token, count, round, timer, mhz[cores]{};
    // 27.3-0.0.7: each change of a level with its time, eight to a line, to lay
    // beside the frames that came late (the GPU's journal).
    struct { unsigned at, to; } steps[8]{};
    unsigned stepped, stepLines;
    unsigned oddCore, oddRest, oddWall;     // the account that made no sense, in microseconds
    unsigned sets, fails, slowest, shownFrames, records, booted[clusters]{};
};
OSDefineMetaClassAndStructors(SurfaceCPU, IOService)
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_idle_seen, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0, SurfaceCPU::seen, "A", "Surface: what the clock of cores without work has done");

bool SurfaceCPU::start(IOService *provider)
{
    if (!surface6::Evidence::wanted() || !IOService::start(provider)) return false;
    if (!surface6::launch<SurfaceCPU, &SurfaceCPU::run>(this)) return false;
    surface6::HeatNote::begin();
    surface6::ClockNote::begin();
    surface6::QuietNote::begin();
    sysctl_register_oid(&sysctl__debug_surface_idle_seen);
    registerService();
    return true;
}

// On the core itself, with interrupts off: at most half a millisecond, 65 us at 4 GHz.
void SurfaceCPU::measure(void *p)
{
    auto &w = *static_cast<Work *>(p);
    uint64_t best = ~0ull, place;
    for (unsigned i = 0; i < tries; ++i) {
        uint64_t begin, end, n = rounds, x = 0;
        __asm__ volatile(
            "isb\n mrs %0, cntpct_el0\n isb\n"
            "1:\n"
            "add %3, %3, %2\n add %3, %3, %2\n add %3, %3, %2\n add %3, %3, %2\n"
            "add %3, %3, %2\n add %3, %3, %2\n add %3, %3, %2\n add %3, %3, %2\n"
            "add %3, %3, %2\n add %3, %3, %2\n add %3, %3, %2\n add %3, %3, %2\n"
            "add %3, %3, %2\n add %3, %3, %2\n add %3, %3, %2\n add %3, %3, %2\n"
            "subs %2, %2, #1\n b.ne 1b\n"
            "isb\n mrs %1, cntpct_el0\n"
            : "=&r"(begin), "=&r"(end), "+r"(n), "+r"(x) :: "cc");
        if (end - begin < best) best = end - begin;
    }
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(place));
    w.ticks = best;
    w.place = uint32_t(place & 0xffffff);
    __atomic_store_n(&w.done, 1u, __ATOMIC_RELEASE);
}

// What the processor says about itself. Every one of these encodings is allocated, and reads as nought where there is no such feature.
uint64_t SurfaceCPU::identity(unsigned n)
{
    uint64_t v = 0;
    switch (n) {
    case 0: __asm__ volatile("mrs %0, midr_el1" : "=r"(v)); break;
    case 1: __asm__ volatile("mrs %0, S3_0_C0_C4_0" : "=r"(v)); break;     // ID_AA64PFR0_EL1
    case 2: __asm__ volatile("mrs %0, S3_0_C0_C4_1" : "=r"(v)); break;     // ID_AA64PFR1_EL1: bits 27:24 for matrices
    case 3: __asm__ volatile("mrs %0, S3_0_C0_C4_4" : "=r"(v)); break;     // ID_AA64ZFR0_EL1
    case 4: __asm__ volatile("mrs %0, S3_0_C0_C4_5" : "=r"(v)); break;     // ID_AA64SMFR0_EL1
    case 5: __asm__ volatile("mrs %0, S3_0_C0_C6_0" : "=r"(v)); break;     // ID_AA64ISAR0_EL1
    case 6: __asm__ volatile("mrs %0, S3_0_C0_C6_1" : "=r"(v)); break;     // ID_AA64ISAR1_EL1
    case 7: __asm__ volatile("mrs %0, S3_0_C0_C6_2" : "=r"(v)); break;     // ID_AA64ISAR2_EL1
    case 8: __asm__ volatile("mrs %0, S3_0_C0_C7_0" : "=r"(v)); break;     // ID_AA64MMFR0_EL1
    case 9: __asm__ volatile("mrs %0, S3_0_C0_C7_1" : "=r"(v)); break;     // ID_AA64MMFR1_EL1
    case 10: __asm__ volatile("mrs %0, S3_0_C0_C7_2" : "=r"(v)); break;    // ID_AA64MMFR2_EL1
    }
    return v;
}

// Sleeps for so long, or until a core has worked for 3 ms since its rest: then which ones.
uint32_t SurfaceCPU::nap(unsigned ms)
{
    // First on the list of who waits for the word, then a look at it: whoever writes it in between ends the sleep.
    assert_wait_timeout(const_cast<uint32_t *>(&surface_clock_wanted), THREAD_UNINT, ms, NSEC_PER_MSEC);
    if (__atomic_load_n(&surface_clock_wanted, __ATOMIC_ACQUIRE)) (void)clear_wait(current_thread(), THREAD_AWAKENED);
    else (void)thread_block(THREAD_CONTINUE_NULL);
    return __atomic_exchange_n(&surface_clock_wanted, 0u, __ATOMIC_ACQ_REL);
}

// On the core itself, with interrupts off, so nothing of it can change meanwhile: whether it has no thread. Its account of the time without work goes on then, also in an interrupt: the kernel ends it
// only behind machine_idle(), and the interrupt comes in there (processor_idle(), osfmk/kern/sched_prim.c).
bool SurfaceCPU::idles(unsigned cpu)
{
    uint64_t used[32], before = 0, behind = 0;
    void *account = cpu < cores && processor_array[cpu] ? static_cast<uint8_t *>(processor_array[cpu]) + recountAt : nullptr;
    if (!account) return false;
    recount_processor_usage(account, used, &before);
    for (const uint64_t from = mach_absolute_time(); mach_absolute_time() - from < 40;) {}      // two microseconds
    recount_processor_usage(account, used, &behind);
    return behind - before >= 20;
}

bool SurfaceCPU::mark(const char *name)
{
    ++step;
    return !trial.put(name);
}

// A step that may end the machine, by its word of the first or of the second time.
bool SurfaceCPU::dare(const char *name)
{
    char word[surface6::DataNote::size + 1];
    snprintf(word, sizeof(word), "%s%s", name, again ? "2" : "");
    return mark(word);
}

void SurfaceCPU::features()
{
    unsigned long long v[11];
    for (unsigned n = 0; n < 11; ++n) v[n] = identity(n);
    log.line("Surface M61 cpufeatures midr=%llx pfr0=%llx pfr1=%llx zfr0=%llx smfr0=%llx isar0=%llx isar1=%llx isar2=%llx mmfr0=%llx mmfr1=%llx mmfr2=%llx\n",
             v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10]);
}

void SurfaceCPU::tell(unsigned state, unsigned why)
{
    log.line("Surface M61 cpu state=%u step=%u why=%u scmi=%u offers=%u bin=%u waited=%u at=%u\n",
             state, step, why, version, attributes, bin, waited, surface6::uptimeMs());
}

unsigned SurfaceCPU::ask(Scmi::Ask what, const uint32_t *send, unsigned n)
{
    const unsigned why = Scmi::ask(io, what, ++token, send, n, answer);
    if (answer.waited > slowest) slowest = answer.waited;
    return why;
}

// The place in the table of the level that is set, COUNT if it is not known.
unsigned SurfaceCPU::current(unsigned n)
{
    const uint32_t which = n;
    return !ask(Scmi::Level, &which, 1) && answer.count ? of[n].place(answer.w[0]) : of[n].count;
}

unsigned SurfaceCPU::set(unsigned n, unsigned place)
{
    if (direct[n]) {
        Still still;
        drop.set(n, of[n].name(place));
        lost[n] = false;
        return 0;
    }
    const uint32_t to[2] = {n, of[n].name(place)};
    const unsigned why = ask(Scmi::SetLevel, to, 2);
    lost[n] = why;
    return why;
}

void SurfaceCPU::fuse()
{
    surface6::Window rom{};
    bin = ~0u;
    if (rom.open(0x361c8000, 0x1000)) bin = rom.get(0x138) & 0x1ff;
    rom.close();
}

void SurfaceCPU::domain(unsigned n)
{
    const auto &d = of[n];
    log.line("Surface M61 cpudomain n=%u why=%u offers=%u sustained=%u top=%u count=%u left=%u\n",
             n, d.why, d.attributes, d.sustainedKhz, d.sustained, d.count, d.left);
    log.line("Surface M61 cpulimits n=%u highest=%u lowest=%u start=%u\n", n, d.highest, d.lowest, booted[n]);
    for (unsigned i = 0; i < d.count; i += 8) {
        unsigned a[8]{};
        const unsigned *k = d.khz + i;
        for (unsigned j = 0; j < 8 && i + j < d.count; ++j) a[j] = d.name(i + j);
        log.line("Surface M61 cpulevels n=%u from=%u a0=%u a1=%u a2=%u a3=%u a4=%u a5=%u a6=%u a7=%u "
                 "k0=%u k1=%u k2=%u k3=%u k4=%u k5=%u k6=%u k7=%u\n",
                 n, i, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], k[0], k[1], k[2], k[3], k[4], k[5], k[6], k[7]);
    }
    for (unsigned i = 0; i < d.count; i += 8) {
        const unsigned *c = d.cost + i;
        log.line("Surface M64 cpucost n=%u from=%u c0=%u c1=%u c2=%u c3=%u c4=%u c5=%u c6=%u c7=%u\n", n, i, c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7]);
    }
}

// Every level of every cluster. False: the platform did not answer as the protocol says.
bool SurfaceCPU::levels()
{
    if (!io.memory.open(Scmi::memory + Scmi::request, Scmi::area, true) || !io.mailbox.open(Scmi::mailbox, 0x8000, true))
        return false;
    if (ask(Scmi::Version, nullptr, 0) || !answer.count) return false;
    version = answer.w[0];
    if (!ask(Scmi::Protocol, nullptr, 0) && answer.count) attributes = answer.w[0];
    for (unsigned n = 0; n < clusters; ++n) {
        auto &d = of[n];
        const uint32_t which = n;
        ask(Scmi::Domain, &which, 1);
        if (d.describe(answer)) {
            d.highest = d.lowest = ~0u;
            if (d.limited() && !ask(Scmi::Limits, &which, 1) && answer.count >= 2) {
                d.highest = answer.w[0];
                d.lowest = answer.w[1];
            }
            // The Surface gives one level with each answer (27.3-0.0.4, which asked
            // eight times and had 8 of 19). As Linux does: until none is left.
            for (unsigned page = 0; page < Scmi::mostLevels; ++page) {
                const uint32_t from[2] = {n, d.count};
                ask(Scmi::Levels, from, 2);
                if (!d.add(answer, version)) break;
            }
        }
        const uint32_t again = n;
        booted[n] = !ask(Scmi::Level, &again, 1) && answer.count ? answer.w[0] : ~0u;
        domain(n);
    }
    return true;
}

// The clock of the cores FROM to TO, one after the other. False: a core did not answer, now or the last time.
bool SurfaceCPU::measureAll(unsigned from, unsigned to)
{
    for (unsigned i = from; i < to; ++i) {
        auto &w = work[i];
        mhz[i] = 0;
        // 27.3-1.1.17: one that did not still has the address, and its late answer would count as the one to this question, with the clock from before.
        if (silent >> i & 1) {
            if (!__atomic_load_n(&w.done, __ATOMIC_ACQUIRE)) return false;
            silent &= ~(1u << i);
        }
        __atomic_store_n(&w.done, 0u, __ATOMIC_RELEASE);
        // The kernel does not send a call to the core that asks.
        const bool on = ml_set_interrupts_enabled(false);
        kern_return_t sent = KERN_SUCCESS;
        if (ml_get_cpu_number_local() == int(i)) measure(&w);
        else sent = cpu_xcall(int(i), measure, &w);
        ml_set_interrupts_enabled(on);
        if (sent != KERN_SUCCESS) continue;
        for (unsigned t = 0; !__atomic_load_n(&w.done, __ATOMIC_ACQUIRE); ++t) {
            if (t == 100) { silent |= 1u << i; return false; }
            IOSleep(1);
        }
        mhz[i] = surface6::cpuMHz(rounds, w.ticks, timer);
    }
    return true;
}

// With the place in the table that was set last, COUNT before there is a table.
bool SurfaceCPU::clock()
{
    if (!measureAll(0, count)) return false;
    if (!round++) {
        log.line("Surface M61 cpuplace timer=%u p0=%u p1=%u p2=%u p3=%u p4=%u p5=%u p6=%u p7=%u p8=%u p9=%u p10=%u p11=%u\n", timer,
                 work[0].place, work[1].place, work[2].place, work[3].place, work[4].place, work[5].place,
                 work[6].place, work[7].place, work[8].place, work[9].place, work[10].place, work[11].place);
    }
    log.line("Surface M61 cpuclock round=%u at=%u set0=%u set1=%u c0=%u c1=%u c2=%u c3=%u c4=%u c5=%u c6=%u c7=%u c8=%u c9=%u c10=%u c11=%u\n",
             round, surface6::uptimeMs(), governor[0].at, governor[1].at, mhz[0], mhz[1], mhz[2], mhz[3], mhz[4], mhz[5],
             mhz[6], mhz[7], mhz[8], mhz[9], mhz[10], mhz[11]);
    return true;
}

// The highest level that may be set is the highest of the table; if something
// has lowered it, it is put back. Whether that helps, PROVE() finds out.
void SurfaceCPU::limits(unsigned n)
{
    const auto &d = of[n];
    // Both 0 at a level above the lowest: none has been set. So it is on the
    // Surface after a start (27.3-0.0.4), and then nothing is written.
    if (d.highest == ~0u || d.place(d.highest) == d.count - 1 ||
        (!d.highest && !d.lowest && d.place(booted[n]))) return;
    const uint32_t to[3] = {n, d.name(d.count - 1), d.name(0)};
    const unsigned why = ask(Scmi::SetLimits, to, 3);
    log.line("Surface M61 cpuraised n=%u why=%u status=%u was=%u now=%u\n", n, why, answer.status, d.highest, to[1]);
}

// A level in the middle, the highest, and that of the boot: set, read back and
// measured. The middle one has to be what the table says. The highest may be
// less, since the firmware has its own limits, but not less than the middle.
unsigned SurfaceCPU::prove(unsigned n)
{
    auto &g = governor[n];
    const unsigned first = n * cores / clusters, end = first + cores / clusters, was = g.at;
    const unsigned places[3] = {g.least(2000), g.count - 1, was};
    unsigned bad = 0, middle = 0;
    for (unsigned k = 0; k < 3; ++k) {
        const unsigned why = set(n, places[k]), want = g.mhz[places[k]];
        unsigned slow = ~0u, fast = 0, back = 0;
        // How long the change takes is not known: look again after 5, 10, 20 and 40 ms.
        for (unsigned ms = 5; ms <= 40; ms *= 2) {
            IOSleep(ms);
            back = current(n);
            if (!measureAll(first, end)) {
                // 27.3-1.1.17: not at a level that was only tried, for nobody sets another one after this.
                unsigned left = 1;
                for (unsigned tries = 0; tries < 3 && left; ++tries) { left = set(n, was); if (left) IOSleep(5); }
                g.at = was;
                log.line("Surface M64 cpuproof n=%u why=%u place=%u left=%u\n", n, unsigned(NoCore), was, left);
                return NoCore;
            }
            slow = ~0u;
            fast = 0;
            for (unsigned i = first; i < end; ++i) {
                if (mhz[i] && mhz[i] < slow) slow = mhz[i];
                if (mhz[i] > fast) fast = mhz[i];
            }
            if (why || (slow >= want - want / 16 && fast <= want + want / 16)) break;
        }
        log.line("Surface M61 cputrial n=%u place=%u want=%u back=%u slow=%u fast=%u why=%u\n",
                 n, places[k], want, back, slow, fast, why);
        if (why) { if (!bad) bad = why; continue; }
        g.at = places[k];
        if (k == 0) {
            middle = fast;
            if (fast < want - want / 16 || fast > want + want / 16) bad = WrongClock;
        } else if (k == 1 && (fast < middle || fast > want + want / 16) && !bad) bad = NoGain;
    }
    return bad;
}

// The way without a message, if it is the one that is known here.
bool SurfaceCPU::fast(unsigned n)
{
    const uint32_t which[2] = {n, Scmi::SetLevel};
    unsigned w[10]{};
    const unsigned why = ask(Scmi::Fast, which, 2);
    for (unsigned i = 0; i < 10 && i < answer.count; ++i) w[i] = answer.w[i];
    log.line("Surface M61 cpufast n=%u why=%u status=%u count=%u w0=%u w1=%u w2=%u w3=%u w4=%u w5=%u w6=%u w7=%u w8=%u w9=%u\n",
             n, why, answer.status, answer.count, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9]);
    return channel.fits(answer);
}

// What the next start is to find.
void SurfaceCPU::remember()
{
    if (!known) mark(noFast ? "nofast" : "ok");
    known = true;
}

// How much of the time since the last call the busiest core of each cluster has
// worked, in percent, and all its cores together. False: the kernel's account makes no sense.
bool SurfaceCPU::load(unsigned (&busy)[clusters], unsigned (&together)[clusters], Account &a)
{
    const uint64_t now = mach_absolute_time(), wall = now - a.looked;
    const bool first = !a.looked;
    bool right = true;
    using surface6::BackWork;
    unsigned none = 0, most[clusters][BackWork::Kinds] = {};
    bool apart[BackWork::Kinds];                    // what these threads do is not counted
    for (unsigned kind = 0; kind < BackWork::Kinds; ++kind) apart[kind] = listening & Back && asks(kind);
    for (unsigned n = 0; n < clusters; ++n) busy[n] = together[n] = 0;
    for (unsigned i = 0; i < count; ++i) {
        uint64_t total = 0;
        auto *core = static_cast<uint8_t *>(processor_array[i]);
        if (!core) return false;
        recount_processor_usage(core + recountAt, usage, &total);
        const uint64_t rest = total - a.idle[i];
        a.idle[i] = total;
        // Less than before: another round, or the last look had counted a thread as in the background that was none any more.
        uint64_t gone[BackWork::Kinds] = {};
        for (unsigned kind = 1; kind < BackWork::Kinds; ++kind) {
            const uint64_t spent = apart[kind] ? back.time(i, drop.round, kind, now) : 0;
            gone[kind] = spent > a.back[i][kind] ? spent - a.back[i][kind] : 0;
            a.back[i][kind] = spent;
        }
        if (first) continue;
        // The core's own clock reads may be a little apart from this one's.
        if (rest > wall + wall / 4 + timer / 500) {
            right = false;
            oddCore = i;
            oddRest = unsigned(rest * 1000000 / timer);
            oddWall = unsigned(wall * 1000000 / timer);
        }
        const unsigned all = rest >= wall ? 0 : unsigned((wall - rest) * 100 / wall), n = i * clusters / cores;
        unsigned share = all;
        for (unsigned kind = 1; kind < BackWork::Kinds; ++kind) {
            unsigned his = gone[kind] >= wall ? 100 : unsigned(gone[kind] * 100 / wall);
            if (his > share) his = share;
            share -= his;
            if (his > most[n][kind]) most[n][kind] = his;
        }
        if (share > busy[n]) busy[n] = share;
        together[n] += share;
        none |= unsigned(!all) << i;
    }
    if (&a == &regular) {
        restedBefore = rested;
        rested = none;
        memcpy(behind, most, sizeof(behind));
    }
    a.window = wall;
    a.looked = now;
    return right;
}

// TO: the cluster times 100 and the place in its table.
void SurfaceCPU::moved(unsigned n)
{
    // When lines are wanted seldom there is one of the last eight moves with each record, and no more.
    if (stepped == 8) { memmove(steps, steps + 1, 7 * sizeof(steps[0])); stepped = 7; }
    steps[stepped++] = {surface6::uptimeMs(), n * 100 + governor[n].at};
    if (stepped == 8 && !seldom()) moves();
}

void SurfaceCPU::moves()
{
    if (!stepped) return;
    for (; stepped < 8; ++stepped) steps[stepped] = {};
    stepped = 0;
    if (!seldom() && stepLines++ >= 1000) return;
    const auto &s = steps;
    log.line("Surface M61 cpumoves t0=%u p0=%u t1=%u p1=%u t2=%u p2=%u t3=%u p3=%u t4=%u p4=%u t5=%u p5=%u t6=%u p6=%u t7=%u p7=%u\n",
             s[0].at, s[0].to, s[1].at, s[1].to, s[2].at, s[2].to, s[3].at, s[3].to, s[4].at, s[4].to, s[5].at, s[5].to,
             s[6].at, s[6].to, s[7].at, s[7].to);
}

void SurfaceCPU::record(unsigned n)
{
    moves();
    log.line("Surface M61 memclock n=%u cache=%u memory=%u sets=%u fails=%u\n", n, memory.vote.at[0] + 1, memory.vote.at[1] + 1, memory.sets, memory.fails);
    log.line("Surface M61 cpugov n=%u at=%u sets=%u fails=%u slowest=%u frames=%u drain=%u supply=%u steps=%u percent=%u quick=%u doubts=%u sures=%u programs=%u\n",
             n, surface6::uptimeMs(), sets, fails, slowest, shownFrames, shared ? surface6::Shared::read(shared->drain) : 0,
             power.supply, power.steps, shared ? surface6::Shared::read(shared->percent) : 0, quicks, doubts, sures, programs);
    for (unsigned c = 0; c < clusters; ++c) {
        auto &t = tally[c];
        const auto &g = governor[c];
        log.line("Surface M61 cputime n=%u cluster=%u mean=%u together=%u now=%u allowed=%u decic=%u low=%u middle=%u high=%u most=%u\n",
                 n, c, t.samples ? t.busy / t.samples : 0, t.samples ? t.together / t.samples : 0, g.mhz[g.at], g.mhz[g.cap],
                 celsius[c] == surface6::Tsens::none ? 0u : unsigned(celsius[c] < 0 ? 0 : celsius[c]), t.ms[0], t.ms[1], t.ms[2], t.ms[3]);
        t = {};
    }
}

// Until something fails; returns why.
// Which cores are to tell when they have work.
void SurfaceCPU::watch()
{
    uint32_t slow = 0;
    // While the other group rests, those that work tell in any case: there may be others that wait for them. And the kernel tells of a program only while there is a bit at all.
    const bool part = quiet.who != surface6::CpuQuiet::All;
    for (unsigned n = 0; n < clusters; ++n) if (governed[n] && (governor[n].slow(power) || (part && !governor[n].resting))) slow |= coresOf(n);
    __atomic_store_n(&surface_clock_slow, slow, __ATOMIC_RELEASE);
    if (shared) surface6::Shared::store(shared->calm, governor[0].byNeed() && slow);      // whether a hand has to wake this
}

// The system is awake again. GOVERN looks at what may have changed: this comes on a thread of the system's, which has others to tell.
IOReturn SurfaceCPU::woken(void *self, void *, UInt32 message, IOService *, void *, vm_size_t)
{
    auto *c = static_cast<SurfaceCPU *>(self);
    if (message == kIOMessageSystemWillSleep) __atomic_store_n(&c->asleep, 1u, __ATOMIC_RELEASE);
    else if (message == kIOMessageSystemHasPoweredOn) { __atomic_store_n(&c->slept, 1u, __ATOMIC_RELEASE); __atomic_store_n(&c->asleep, 0u, __ATOMIC_RELEASE); }
    else if (message == kIOMessageSystemWillNotSleep) __atomic_store_n(&c->asleep, 0u, __ATOMIC_RELEASE);       // called off
    else return kIOReturnSuccess;
    thread_wakeup(const_cast<uint32_t *>(&surface_clock_wanted));       // and the driver looks
    return kIOReturnSuccess;
}

// 27.3-1.0.21. Another mode (Shared::mode). Work leaves the cores that are to rest before their clock falls, and comes back to them when it has risen. They rest only while the clock of
// the others can be changed: those do all the work then. AGAIN: after a sleep. XNU keeps what it was told (sched_restore_available_cores_after_sleep), but the power processor may have given
// the cores another level, and a cluster that rests would never be set again by load.
void SurfaceCPU::turn(unsigned mode, bool again)
{
    const bool rests = mode == surface6::Shared::Saver && governed[0];
    const unsigned before = fails;
    quiet.leave(surface6::uptimeMs());
    if (mode != surface6::Shared::Balanced) listen(mode == surface6::Shared::Saver ? listening & Back : 0);      // the clock of idle cores is for the balanced mode, and the performance mode knows neither
    arrange(rests ? surface6::CorePick::Faster : surface6::CorePick::Nobody, mode, again);
    log.line("Surface M61 cpumode at=%u now=%u rests=%u first=%u second=%u fails=%u\n", surface6::uptimeMs(), mode, rests, governor[0].mhz[governor[0].at], governor[1].mhz[governor[1].at], fails - before);
}

// Who rests from now on (CorePick::Rests). Where work comes has its clock before it comes, and where it leaves loses it after.
void SurfaceCPU::arrange(unsigned who, unsigned mode, bool again)
{
    const unsigned now = surface6::uptimeMs(), other = who ? 2 - who : clusters;       // OTHER: the group that works alone
    const auto set1 = [&](unsigned n) {
        auto &g = governor[n];
        const unsigned want = g.turn(mode, who == n + 1, power, now);
        if ((want == g.at && !again && !lost[n]) || !governed[n]) return;
        if (set(n, want)) { ++fails; return; }          // the next look tries it again
        ++sets;
        g.at = want;
        moved(n);
    };
    for (unsigned n = 0; n < clusters; ++n) if (who != n + 1) set1(n);
    if (pick.resting != who && who == surface6::CorePick::Faster) pick.prefer(false);      // nobody prefers cores that rest
    pick.rest(static_cast<surface6::CorePick::Rests>(who));
    if (other < clusters) set1(1 - other);
    pick.follow(governed[1]);
}

// 27.3-1.1.11. ASKED: the bits that ended the sleep; BUSY: a core has worked without a rest at the usual clock. True: another arrangement stands now, and nobody knows yet what each core has to do.
bool SurfaceCPU::calmly(uint32_t asked, bool busy, unsigned now, bool whole)
{
    using surface6::CpuQuiet;
    using surface6::CorePick;
    const bool balanced = governor[0].mode == surface6::Shared::Balanced, can = balanced && governed[0] && governed[1];
    const unsigned level = can ? unsigned(__atomic_load_n(&quietWanted, __ATOMIC_RELAXED)) : 0, input = shared ? surface6::Shared::read(shared->inputAt) : 0, before = quiet.who;
    quiet.soon = listening & Idle;
    quiet.stay = __atomic_load_n(&stayWanted, __ATOMIC_RELAXED);
    const bool touched = input && now - input < quiet.inputFor();
    const unsigned who = quiet.look(level, {touched, asked >> 31 != 0, busy, disk.on, crowded, doing, governor[1].mean}, now, whole);
    for (auto &g : governor) { g.need = level != 0; g.input = touched || disk.hard; }
    governor[0].restPlace = governor[0].least(surface6::CpuGovernor::idle);                 // it takes the interrupts of all devices, as on a still desktop
    if (who == before || !balanced) return false;
    arrange(who == CpuQuiet::Little ? CorePick::Faster : who == CpuQuiet::One ? CorePick::Slower : CorePick::Nobody, surface6::Shared::Balanced);
    surface6::QuietNote::changes = quiet.changes;
    surface6::QuietNote::why = quiet.why;
    for (unsigned i = 0; i < surface6::QuietNote::reasons; ++i) surface6::QuietNote::of[i] = quiet.reasons[i];
    // What ended the time on the slower cores gets everything at once on the faster ones.
    if (before == CpuQuiet::Little && (quiet.why == CpuQuiet::Program || quiet.why == CpuQuiet::Busy)) {
        auto &g = governor[1];
        if (const unsigned want = g.program(power, now); want != g.at) { if (set(1, want)) ++fails; else { ++sets; g.at = want; moved(1); } }
    }
    return true;
}

// 27.3-1.1.8. Each bit of WHICH is a cluster that may have more work than a burst (CpuGovernor::patient). The next look counts from here; not by need, where pictures at every refresh would keep the
// regular looks away for good. True: one of them has.
bool SurfaceCPU::lookAgain(unsigned which, unsigned (&busy)[clusters], unsigned (&together)[clusters])
{
    unsigned us = 0;
    const unsigned ms = unsigned(__atomic_load_n(&patienceWanted, __ATOMIC_RELAXED));
    for (unsigned n = 0; n < clusters; ++n) if (which >> n & 1) { const unsigned hers = governor[n].patience(ms, power); if (hers > us) us = hers; }
    // What is left of the burst is not looked at, or its end would count as more.
    auto &account = governor[0].byNeed() ? again_ : regular;
    bool any = false;
    if (governor[0].byNeed()) {
        // Whether a core works on through all of it. At its end alone there may be the next picture's burst.
        (void)load(busy, together, account);
        const unsigned from = surface6::uptimeMs(), whole = (us + 999) / 1000;
        for (unsigned gone = 0; !(kept >> 30) && unsigned(__builtin_popcount(kept)) < cores / clusters && gone < whole; gone = surface6::uptimeMs() - from) kept |= nap(whole - gone);
        if (kept >> 30 || unsigned(__builtin_popcount(kept)) >= cores / clusters) return false;      // a hand, a program or a crowd does not wait for the end of this
        // What the cores have said meanwhile is answered by this look, unless they are so many that others may be waiting.
        kept |= __atomic_exchange_n(&surface_clock_wanted, 0u, __ATOMIC_ACQ_REL);
        gone |= kept;
        for (unsigned n = 0; n < clusters; ++n) if (unsigned(__builtin_popcount(gone & coresOf(n))) == cores / clusters) return false;
        kept &= 3u << 30;
    } else {
        IOSleep((us + 500) / 1000);
        (void)load(busy, together, account);
        IOSleep(surface6::CpuGovernor::againMs);
    }
    (void)load(busy, together, account);
    ++doubts;
    for (unsigned n = 0; n < clusters; ++n) {
        auto &g = governor[n];
        const unsigned want = which >> n & 1 ? g.sure(busy[n], together[n], power, surface6::uptimeMs()) : g.at;
        if (want == g.at) continue;
        ++sures;
        any = true;
        if (set(n, want)) { ++fails; continue; }        // the next look finds out whether that is the end
        ++sets;
        g.at = want;
        moved(n);
        memory.follow(g.mhz[want], surface6::uptimeMs());
    }
    return any;
}

static unsigned kindOf(const struct perfcontrol_thread_data *t)
{
    return !t ? surface6::BackWork::Front : t->perfctl_class == PERFCONTROL_CLASS_BACKGROUND ? surface6::BackWork::Behind : t->perfctl_class == PERFCONTROL_CLASS_UTILITY ? surface6::BackWork::Utility : surface6::BackWork::Front;
}

// What a kind of thread may ask for, in MHz, or 0: as much as all others.
unsigned SurfaceCPU::asks(unsigned kind)
{
    using surface6::BackWork;
    return kind == BackWork::Behind ? unsigned(__atomic_load_n(&backWanted, __ATOMIC_RELAXED)) : kind == BackWork::Utility ? unsigned(__atomic_load_n(&utilityWanted, __ATOMIC_RELAXED)) : 0;
}

// In the middle of a change of threads, with interrupts off: see IdleClock.h for what is not done here.
void SurfaceCPU::changed(perfcontrol_event event, uint32_t cpu, uint64_t now, uint32_t, struct perfcontrol_thread_data *, struct perfcontrol_thread_data *on, struct perfcontrol_cpu_counters *, uint64_t *)
{
    const unsigned uses = __atomic_load_n(&told->heardFor, __ATOMIC_RELAXED);
    if (uses & Idle) told->drop.changed(cpu, event == IDLE, now);
    if (uses & Back) told->back.changed(cpu, __atomic_load_n(&told->drop.round, __ATOMIC_RELAXED), kindOf(on), now);
}

// At the end of a thread's time on a core, if it goes on: one that fills a core by itself does not change, and nobody would know that it is in the background. The other events may be about a thread that is
// not on this core. From the timer's interrupt.
void SurfaceCPU::updated(perfcontrol_event event, uint32_t cpu, uint64_t now, uint32_t, struct perfcontrol_thread_data *on, uint64_t *)
{
    if (event == QUANTUM_EXPIRY && __atomic_load_n(&told->heardFor, __ATOMIC_RELAXED) & Back) told->back.changed(cpu, __atomic_load_n(&told->drop.round, __ATOMIC_RELAXED), kindOf(on), now);
}

// A core that has no thread says so, if it has not. False: it does not take the question now.
bool SurfaceCPU::askCore(unsigned i)
{
    const Still still;
    return unsigned(ml_get_cpu_number_local()) == i || cpu_xcall(int(i), [](void *self) {
        const auto here = unsigned(ml_get_cpu_number_local());
        if (idles(here)) static_cast<SurfaceCPU *>(self)->drop.changed(here, true, mach_absolute_time());
    }, this) == KERN_SUCCESS;
}

// From the driver's own thread. When this returns after the end, no core writes from CHANGED any more, also not one that comes late, and each group has the level that the driver wants.
void SurfaceCPU::listen(unsigned to)
{
    if (to == listening) return;
    if (to && listening) listen(0);         // from the beginning, for the other use has heard nothing until now
    if (to) {
        __atomic_store_n(&heardFor, to, __ATOMIC_RELEASE);
        static struct sched_perfcontrol_callbacks calls;
        calls.version = SCHED_PERFCONTROL_CALLBACKS_VERSION_5;
        calls.csw = changed;
        calls.state_update = to & Back ? updated : nullptr;
        told = this;
        drop.begin(timer / 1000, mach_absolute_time());
        sched_perfcontrol_register_callbacks(&calls, 0);
        // Every core counts as at work until it has said that it is idle, and one without any thread would not say it for long. So each is asked once, and answers for itself. This thread's own core does
        // it when this thread sleeps.
        if (to & Idle) for (unsigned i = 0; i < count; ++i) for (unsigned tries = 0; tries < 5 && !askCore(i); ++tries) IOSleep(1);     // it has not taken the last one yet
    } else {
        drop.end();
        sched_perfcontrol_register_callbacks(nullptr, 0);
        while (!drop.empty()) IOSleep(1);       // who is inside goes on for a microsecond; who comes now finds it closed (IdleClock.h, THE END)
        for (unsigned n = 0; n < clusters; ++n) if (direct[n]) { Still still; drop.allow(n, false, drop.group[n].lowest); }
    }
    listening = to;
    log.line("Surface M64 cpuidle on=%u back=%u why=%u falls=%u+%u backs=%u+%u repaired=%u+%u at=%u\n", to & Idle, to >> 1, drop.why, drop.group[0].falls, drop.group[1].falls, drop.group[0].backs, drop.group[1].backs,
             drop.group[0].repaired, drop.group[1].repaired, surface6::uptimeMs());
}

// At each regular look: whether it is wanted, and the second way out.
void SurfaceCPU::fall(unsigned (&busy)[clusters])
{
    const unsigned mode = governor[0].mode;
    const bool awake = !__atomic_load_n(&asleep, __ATOMIC_ACQUIRE);
    const bool falls = awake && mode == surface6::Shared::Balanced && idleOn() && !drop.why && direct[1] && governed[1];
    listen((falls ? unsigned(Idle) : 0) | (awake && mode != surface6::Shared::Performance && (asks(surface6::BackWork::Behind) || asks(surface6::BackWork::Utility)) ? unsigned(Back) : 0));
    if (!(listening & Idle)) return;
    static_assert(surface6::IdleClock<Bells>::restUs == idleRestBuiltIn);
    drop.limit(unsigned(__atomic_load_n(&idleRest, __ATOMIC_RELAXED)));
    // A core without work for two looks that counts as one with work, and has said nothing meanwhile, keeps the clock of its group up for as long as no thread comes to it. One that says something now and
    // then is not meant: with a still screen some core has a few microseconds of work at every third look, and asking it only woke it once more (200 to 330 times in ten seconds, 27.3-1.1.17).
    muteBefore = mute;
    mute = 0;
    for (unsigned i = 0; i < count; ++i) {
        const unsigned now = __atomic_load_n(&drop.core[i].rests, __ATOMIC_RELAXED) + __atomic_load_n(&drop.core[i].works, __ATOMIC_RELAXED);
        mute |= unsigned(now == words[i]) << i;
        words[i] = now;
    }
    const unsigned working = __atomic_load_n(&drop.group[0].working, __ATOMIC_RELAXED) | __atomic_load_n(&drop.group[1].working, __ATOMIC_RELAXED) << cores / clusters;
    for (unsigned odd = rested & restedBefore & mute & muteBefore & working; odd; odd &= odd - 1) { ++asked; (void)askCore(unsigned(__builtin_ctz(odd))); }
    bool right = true;
    for (unsigned n = 0; n < clusters; ++n) {
        if (!direct[n] || !governed[n]) continue;
        const unsigned lowest = of[n].name(n ? 0 : governor[0].least(surface6::CpuGovernor::idle));     // the first one takes the interrupts of all devices
        Still still;
        if (!drop.group[n].may || drop.group[n].lowest != lowest) drop.allow(n, true, lowest);
        else right &= drop.look(n, busy[n], regular.window, regular.looked);
    }
    if (!right) listen(listening & ~Idle);          // it says why
}

int SurfaceCPU::seen(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    constexpr size_t room = 1400;
    const auto *c = told;
    auto *const text = static_cast<char *>(IOMallocData(room));
    if (!text) return ENOMEM;
    size_t at = 0;
    const auto say = [&](const char *format, auto... v) { const int n = snprintf(text + at, room - at, format, v...); if (n > 0) at += size_t(n) < room - at ? size_t(n) : room - at - 1; };
    if (!c) say("on=0 first=%d rest=%d", firstDone, idleRest);
    else {
        const auto &d = c->drop;
        say("on=%u why=%u first=%d firstwhy=%u rest=%d asked=%u", c->listening & Idle, d.why, firstDone, c->firstWhy, idleRest, c->asked);
        // WORKING: the cores that count as such, a bit each. TARGET, LOWEST, WRITTEN: names of levels. LAST, LONGEST: microseconds that no core of the group had work. LASTS: how many of those were up to 100,
        // 250, 500, 1000, 2000, 4000 us and more, by a sample at each of the driver's looks.
        for (unsigned n = 0; n < clusters; ++n) {
            const auto &g = d.group[n];
            say(" falls%u=%u backs%u=%u low%u=%llu repaired%u=%u", n, g.falls, n, g.backs, n, (unsigned long long)(g.low / d.ms), n, g.repaired);
            say(" working%u=%x target%u=%u lowest%u=%u written%u=%u last%u=%u longest%u=%u", n, g.working, n, g.target, n, g.lowest, n, g.written, n, d.us(g.last), n, d.us(g.longest));
            for (unsigned i = 0; i < d.bins; ++i) say(i ? ",%u" : " lasts%u=%u", i ? g.lasts[i] : n, g.lasts[i]);
        }
        // How often each core has said that it has no work, and that it has some.
        for (unsigned i = 0; i < cores; ++i) say("%s%u:%u", i ? "," : " cores=", d.core[i].rests, d.core[i].works);
    }
    const int err = SYSCTL_OUT(req, text, at + 1);
    IOFreeData(text, room);
    return err;
}

// 27.3-1.1.14. The first group's own two words, each step behind the one before (firstSwitch). Everything else is set by message meanwhile, and the level that was set comes back.
void SurfaceCPU::firstStep(unsigned to)
{
    using surface6::FastChannel;
    auto &g = governor[0];
    const unsigned was = g.at;
    firstWhy = 0;
    if (!to) {                          // by message again
        if (direct[0]) { listen(0); direct[0] = false; if (set(0, was)) ++fails; }
        __atomic_store_n(&firstDone, 0, __ATOMIC_RELEASE);
        return;
    }
    if (to == 1) {
        const uint32_t which[2] = {0, Scmi::SetLevel};
        if (ask(Scmi::Fast, which, 2) || !firstChannel.fits(answer, FastChannel::first)) firstWhy = 1;
        static constexpr unsigned three[] = {1500, 2200, 3000};
        for (const unsigned wanted : three) {
            const unsigned place = g.least(wanted);
            if (firstWhy) break;
            if (place > g.cap) { firstWhy = 8; break; }         // too warm for it now
            if (set(0, place)) { firstWhy = 2; break; }
            IOSleep(10);
            const unsigned said = current(0), word = io.mailbox.get(FastChannel::level);
            log.line("Surface M64 cpufirst step=1 set=%u said=%u word=%u name=%u\n", place, said, word, of[0].name(place));
            if (said != place || word != of[0].name(place)) firstWhy = 3;
        }
        if (set(0, was)) { ++fails; firstWhy = firstWhy ? firstWhy : 2; }
    } else if (to == 2) {
        firstWhy = firstWrite(was, "same");
        if (!firstWhy) (void)surface6::DataNote::write(firstNote, "fine");      // or the next start would take it for a step that never ended
    } else {
        const unsigned other = g.least(2200) == was ? g.least(1500) : g.least(2200);
        firstWhy = other > g.cap ? 8 : firstWrite(other, "other");
        if (!firstWhy) firstWhy = firstWrite(was, "other");
        if (!firstWhy) {
            (void)surface6::DataNote::write(firstNote, "fine");
            drop.io.page[0] = &io.mailbox;
            drop.io.ring[0] = firstChannel.ring;
            direct[0] = true;
            (void)set(0, was);          // so that IdleClock.h knows it
        }
    }
    if (firstWhy && to > 1 && set(0, was)) ++fails;
    log.line("Surface M64 cpufirst step=%u why=%u direct=%u\n", to, firstWhy, direct[0]);
    __atomic_store_n(&firstDone, firstWhy ? 9 : int(to), __ATOMIC_RELEASE);     // 9: nothing more in this start
}

// 4: an earlier start has ended at a step, or the word cannot be written; 5: the word does not stay; 6: the power processor says another level; 7: the cores have another clock, or one was not measured.
unsigned SurfaceCPU::firstWrite(unsigned place, const char *word)
{
    using surface6::FastChannel;
    char old[surface6::DataNote::size + 1];
    const int err = surface6::DataNote::read(firstNote, old);
    if (!strcmp(word, "same") && (err ? err != ENOENT : strncmp(old, "fine", 4))) return 4;
    if (surface6::DataNote::write(firstNote, word)) return 4;
    const unsigned name = of[0].name(place), want = governor[0].mhz[place];
    io.mailbox.set(FastChannel::level, name);
    __asm__ volatile("dsb sy" ::: "memory");
    io.mailbox.set(FastChannel::bell, firstChannel.ring);
    IOSleep(10);
    const unsigned back = io.mailbox.get(FastChannel::level), said = current(0);
    unsigned slow = 0, fast = 0;
    for (unsigned tries = 0; tries < 3 && !slow; ++tries) {             // a core that had not taken the last call yet is 0
        if (!measureAll(0, cores / clusters)) return 7;
        slow = fast = mhz[0];
        for (unsigned i = 1; i < cores / clusters; ++i) { if (mhz[i] < slow) slow = mhz[i]; if (mhz[i] > fast) fast = mhz[i]; }
    }
    log.line("Surface M64 cpufirst %s place=%u want=%u word=%u back=%u said=%u slow=%u fast=%u\n", word, place, want, name, back, said, slow, fast);
    return back != name ? 5 : said != place ? 6 : slow < want - want / 16 || fast > want + want / 16 ? 7 : 0;
}

unsigned SurfaceCPU::govern()
{
    using surface6::uptimeMs;
    const unsigned begin = uptimeMs();
    unsigned busy[clusters], together[clusters], strange = 0, inRow = 0, last = begin, told = begin, warmth = 0, clocked = begin, clocks = 0;
    (void)load(busy, together);
    gone = 0;
    for (bool eager = false, shown = false;;) {
        const bool rest = frames.last == 0 || uptimeMs() - frames.last > 1000;
        watch();
        uint32_t asked = kept ? 0 : nap(!eager && rest && tally[0].samples && busy[0] < 20 && busy[1] < 20 ? 20 : 8);
        asked |= kept;
        kept = 0;
        eager = false;
        // A program is being started (kernel/patches/surface-desktop/0044): the group where work goes first gets its highest level at once.
        unsigned doubts = 0;
        const unsigned first = governed[1] ? 1 : 0;
        // All cores of one group want more: there may be others that wait for one of them.
        gone |= asked;
        bool urgent = asked & surface6::InputSign::bit;         // all groups that work get the usual clock, without a second look
        for (unsigned n = 0; n < clusters; ++n) if (governor[n].byNeed() && unsigned(__builtin_popcount(gone & coresOf(n))) == cores / clusters) { crowded = surface6::CpuQuiet::crowd; gone = 0; urgent = true; }
        if (urgent || asked >> 31) eager = calmly(asked, false, uptimeMs());
        const bool starts = asked >> 31 && governed[first] && (governor[first].patient(power, shown) || governor[first].byNeed() || __atomic_load_n(&startsWanted, __ATOMIC_RELAXED) == 1);
        for (unsigned n = 0; n < clusters; ++n) {
            auto &g = governor[n];
            const bool rush = urgent && g.byNeed(), asks = governed[n] && (rush || asked & coresOf(n));
            const bool program = starts && n == first;
            if (!program && !rush && asks && g.patient(power, shown)) { doubts |= 1u << n; continue; }
            const unsigned want = program ? g.program(power, uptimeMs()) : asks ? g.quick(power, uptimeMs()) : g.at;
            programs += program;
            if (want == g.at) continue;
            if (set(n, want)) { ++fails; continue; }        // the look below finds out whether that is the end, and it must not wait for ever
            eager = true;
            ++sets;
            ++quicks;
            g.at = want;
            moved(n);
            memory.follow(g.mhz[want], uptimeMs());         // as if it were busy all the time, which it is since 3 ms
        }
        // The next look counts from here: with the rest before it even a core that never stops would seem half busy, and stay below its highest level.
        if (eager) { (void)load(busy, together); continue; }
        if (doubts) {
            const bool restless = lookAgain(doubts, busy, together);
            if (!governor[0].byNeed() && uptimeMs() - last < 50) continue;      // with pictures at every refresh there would be no regular look any more
            doubts = 0;                     // that is answered
            // Who works on and on among the slower cores goes to the faster ones now.
            if (restless && quiet.who == surface6::CpuQuiet::Little && calmly(0, true, uptimeMs())) { (void)load(busy, together); eager = true; continue; }
        }
        // Too short a time to say how busy somebody is: with a picture at every refresh it would end in each burst, and everything went up to the highest clock.
        if (asked && governor[0].byNeed() && mach_absolute_time() - regular.looked < timer / 1000 * 8) continue;
        if (__atomic_exchange_n(&slept, 0u, __ATOMIC_ACQUIRE)) {
            if (cached) {
                cache.woken(log);
                log.line("Surface M61 cpucachewake why=%u size=%x state=%x lost=%u\n", cache.why, cache.size, cache.state, cache.lost);
            }
            if (governor[0].mode == surface6::Shared::Saver) turn(surface6::Shared::Saver, true);
            else arrange(pick.resting, governor[0].mode, true);         // the power processor may have given the cores other levels: what is set is told again
        }
        if (const unsigned mode = surface6::Shared::mode(shared); mode != governor[0].mode) turn(mode);
        const bool right = load(busy, together);
        strange = right ? 0 : strange + 1;
        if (strange == 50) return BadAccount;
        if (!right) continue;
        const unsigned now = uptimeMs(), passed = now - last;
        last = now;
        shownFrames = shared ? surface6::Shared::read(shared->frames) : 0;
        const bool shows = frames.look(shownFrames, now), works = disk.look(shared ? surface6::Shared::read(shared->disk) : 0, now);
        const bool moving = shows || works;
        crowded = doing = gone = 0;
        bool restless = false;
        for (unsigned n = 0; n < clusters; ++n) {
            if (together[n] > crowded) crowded = together[n];
            // Interrupts, or a thread that is bound to its core, keep a group busy that is to rest: then it is needed.
            if (governor[n].resting && governor[n].byNeed() && busy[n] >= 50) crowded = surface6::CpuQuiet::crowd;
            doing += governor[n].mhz[governor[n].at] * together[n] / 100;
            restless |= governed[n] && busy[n] >= surface6::CpuGovernor::surely && !governor[n].resting && !governor[n].slow(power);
        }
        fall(busy);
        if (const int step = __atomic_load_n(&firstWanted, __ATOMIC_RELAXED), done = __atomic_load_n(&firstDone, __ATOMIC_RELAXED); governed[0] && done != 9 && step != done) {
            if (!step || step == done + 1) {
                firstStep(unsigned(step));
                (void)load(busy, together);
                continue;
            }
            int late = step;                // from somebody who was slow while others went back to 0: it counts for nothing
            (void)__atomic_compare_exchange_n(&firstWanted, &late, done, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
        }
        surface6::QuietNote::add(quiet.who, passed, governor[0].mhz[governor[0].at], governor[1].mhz[governor[1].at]);
        surface6::QuietNote::sets = sets;
        for (unsigned n = 0; n < clusters; ++n) surface6::QuietNote::does(n, governor[n].mean, governor[n].meanAll, behind[n][surface6::BackWork::Behind], behind[n][surface6::BackWork::Utility], governor[n].easy && !governor[n].resting ? passed : 0);
        static_assert(surface6::QuietNote::filmNos == surface6::CpuGovernor::FilmNos);
        if (const unsigned n = quiet.who == surface6::CpuQuiet::Little ? 0 : 1; filmWanted) surface6::QuietNote::noFilm(governor[n].filmNo, passed);
        shown = shows;
        power.look(shared);
        unsigned need = 0;
        for (unsigned n = 0; n < clusters; ++n) {
            unsigned most = busy[n];
            for (const unsigned his : behind[n]) if (his > most) most = his;
            if (const unsigned works = governor[n].mhz[governor[n].at] * most / 100; works > need) need = works;
        }
        memory.follow(need, now);
        pick.follow(governed[1]);
        if (quiet.who == surface6::CpuQuiet::Little && governor[0].mean > surface6::CpuQuiet::steady) restless = true;
        if (calmly(0, restless, now, true)) { (void)load(busy, together); eager = true; continue; }
        const bool warm = now - warmth >= 500;
        if (warm) warmth = now;
        if (warm) {
            for (unsigned n = 0; n < clusters; ++n) governor[n].heat(celsius[n] = surface6::Tsens::hottest(heat[n].tm, heat[n].rom, 1, 12));
            surface6::HeatNote::say(surface6::Tsens::shown(celsius, clusters));
        }
        for (unsigned n = 0; n < clusters; ++n) if (governed[n]) surface6::ClockNote::say(n, governor[n].mhz[governor[n].at], governor[n].mhz[governor[n].cap]);
        for (unsigned n = 0; n < clusters; ++n) {
            auto &g = governor[n];
            auto &t = tally[n];
            t.busy += busy[n];
            t.together += together[n];
            ++t.samples;
            g.floor = works ? 0 : unsigned(__atomic_load_n(&floorWanted, __ATOMIC_RELAXED));
            g.film = unsigned(__atomic_load_n(&filmWanted, __ATOMIC_RELAXED));
            g.disk = disk.hard;
            g.behind = 0;
            for (unsigned kind = 1; kind < surface6::BackWork::Kinds; ++kind) if (behind[n][kind] >= 10 && asks(kind) > g.behind) g.behind = asks(kind);
            const unsigned is = g.mhz[g.at];
            t.ms[is < 1500 ? 0 : is < 2500 ? 1 : is < 3450 ? 2 : 3] += passed;
            const unsigned want = g.next(busy[n], together[n], moving, power, now);
            if (g.doubt && governed[n]) doubts |= 1u << n;
            if ((want == g.at && !lost[n]) || !governed[n]) continue;
            if (const unsigned why = set(n, want)) {
                ++fails;
                if (++inRow == 5) return why;
            } else {
                ++sets;
                inRow = 0;
                g.at = want;
                moved(n);
            }
        }
        if (doubts) (void)lookAgain(doubts, busy, together);
        if (now - begin >= 60000) { remember(); __atomic_store_n(&idleDue, true, __ATOMIC_RELAXED); }
        if (now - told >= (seldom() ? 300000u : records < 90 ? 10000u : 60000u)) {
            told = now;
            record(++records);
        }
        if (clocks < 10 && now - clocked >= 60000) {
            clocked = now;
            ++clocks;
            if (!clock()) return NoCore;
        }
    }
}

// 27.3-0.9.38. Once, at the start: what the firmware has left on for nobody (UnusedParts.h).
void SurfaceCPU::clearUnused()
{
    struct Clocks : surface6::Window { static void pause(unsigned us) { IODelay(us); } } clocks;
    surface6::UnusedParts<Clocks> parts{clocks};
    const bool there = clocks.open(parts.place, parts.bytes, true);
    if (there) parts.clear();
    clocks.close();
    log.line("Surface M61 unused there=%u ran=%u off=%u stuck=%u\n", there, parts.ran, parts.off, parts.stuck);
}

void SurfaceCPU::run()
{
    bin = ~0u;
    if (log.find(5)) shared = log.shared();
    clearUnused();
    unsigned wanted = 1;
    if (PE_parse_boot_argn("surface-cpu", &wanted, sizeof(wanted)) && !wanted) return tell(Off, 0);
    for (; !surface6::DataVolume::mounted(true); ++waited) {
        if (waited == 600) return tell(NoVolume, 0);
        IOSleep(100);
    }
    features();
    char word[surface6::DataNote::size + 1];
    trial.begin(note);
    const int err = surface6::DataNote::read(note, word);
    known = !err && !strncmp(word, "ok", 2);
    // Broken off once: once more.
    again = !err && (!strncmp(word, "ask ", 4) || !strncmp(word, "set ", 4) || !strncmp(word, "fast ", 5));
    // The last start has got through all but the second cluster's way, for the second time.
    noFast = !err && (!strncmp(word, "fast2", 5) || !strncmp(word, "nofast", 6));
    if (noFast) { mark("nofast"); step = 0; known = true; }
    uint64_t hz;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(hz));
    timer = unsigned(hz);
    const unsigned most = unsigned(ml_get_cpu_count());
    count = most < cores ? most : cores;
    // What the firmware runs the cores at, before anybody asks it for something.
    governor[0].at = governor[1].at = ~0u;
    if (!clock()) return tell(Stopped, NoCore);
    // The first letter says where the last start ended.
    if (!known && !again && err != ENOENT) return tell(Skipped, err ? 0 : unsigned(uint8_t(word[0])));
    for (unsigned i = 0; i < cores; ++i)
        if (count != cores || work[i].place >> 16 != i * clusters / cores) return tell(Stopped, BadPlace);
    if (!known && !dare("ask")) return tell(NoVolume, 1);
    fuse();
    pick.begin();
    const bool faster = memory.begin();
    log.line("Surface M61 memswitch fits=%u cache=%u memory=%u unit0=%u width0=%u unit1=%u width1=%u\n", faster,
             memory.vote.address[0], memory.vote.address[1], memory.vote.unit[0], memory.vote.width[0], memory.vote.unit[1], memory.vote.width[1]);
    const bool answered = levels();
    tell(answered ? Read : Stopped, answer.why);
    if (!answered) return;
    if (!clock()) return tell(Stopped, NoCore);
    for (unsigned n = 0; n < clusters; ++n) {
        const unsigned now = of[n].place(booted[n]);
        if (!of[n].usable() || now == of[n].count) {
            tell(Stopped, BadTable);
            if (!known) mark("ok");     // asking has done no harm
            return;
        }
        governor[n].table(of[n].count, of[n].khz, now);
        heat[n].tm.open(surface6::Tsens::tmOf(2 * n), 0x1000);
        heat[n].rom.open(surface6::Tsens::srotOf(2 * n), 0x1000);
    }
    if (!known && !dare("set")) return tell(NoVolume, 2);
    unsigned why = 0;
    limits(0);
    governed[0] = !(why = prove(0));
    if (!noFast && fast(1)) {
        if (!known && !dare("fast")) return tell(NoVolume, 3);
        if (second.open(surface6::FastChannel::second, 0x1000, true)) {
            direct[1] = true;
            drop.io.page[1] = &second;
            drop.io.ring[1] = channel.ring;
            const unsigned no = prove(1);
            governed[1] = !no;
            if (no) why = no;
        }
    }
    log.line("Surface M61 cpuruns first=%u second=%u nofast=%u why=%u again=%u\n", governed[0], governed[1], noFast, why, again);
    unsigned share = 1;
    (void)PE_parse_boot_argn("surface_cpu_cache", &share, sizeof(share));
    cache.begin<surface6::DataNote>(log, cacheNote, share);
    log.line("Surface M61 cpucache why=%u size=%x state=%x\n", cache.why, cache.size, cache.state);
    cached = !cache.why;
    if (getPMRootDomain()) (void)registerSleepWakeInterest(&SurfaceCPU::woken, this, nullptr);
    if (governed[0] || governed[1]) {
        tell(Governs, 0);
        // The checks are passed. What REMEMBER writes after a minute is also right for a system that goes down in order before.
        if (!known) trial.expect("ok");
        why = govern();
        trial.expect(nullptr);
        surface6::HeatNote::say(-1);        // nobody looks any more
        for (unsigned n = 0; n < clusters; ++n) surface6::ClockNote::say(n, 0, 0);
        __atomic_store_n(&surface_clock_slow, 0u, __ATOMIC_RELEASE);
    } else {
        if (!why) why = NotSet;
        remember();         // the machine has survived it, and the next start will find the same
    }
    listen(0);
    pick.rest(surface6::CorePick::Nobody);
    pick.follow(false);
    if (shared) surface6::Shared::store(shared->calm, 0);
    // Left as the boot had them, or as near as can be told.
    for (unsigned n = 0; n < clusters; ++n) if (n == 0 || direct[n]) (void)set(n, of[n].place(booted[n]));
    if (why == BadAccount) log.line("Surface M61 cpuaccount core=%u rest=%u wall=%u\n", oddCore, oddRest, oddWall);
    tell(Stopped, why);
    (void)clock();
}

extern "C" kern_return_t surface_cpu_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_cpu_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
