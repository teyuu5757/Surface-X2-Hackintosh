// SPDX-License-Identifier: BSD-2-Clause-Patent
// What SurfaceCPU.cpp needs of the kernel and of the Surface, for test_cpu.py: a
// clock that only moves when somebody waits, twelve cores whose speed follows the
// levels, the power processor behind its channel, and the note's file.
#undef NDEBUG
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cerrno>
#include <cmath>
#include <algorithm>
#include <string>
#include <vector>
#include <stdint.h>
typedef int kern_return_t;
enum { KERN_SUCCESS = 0, KERN_FAILURE = 5 };
struct kmod_info_t;
#define SURFACE_VERSION "test"
#define M5_PORT 3
#define OSDeclareDefaultStructors(x)
#define OSDefineMetaClassAndStructors(x, y)
typedef int IOReturn;
typedef uint32_t UInt32;
typedef size_t vm_size_t;
enum : UInt32 { kIOReturnSuccess = 0, kIOMessageSystemWillSleep = 0xe0000280, kIOMessageSystemHasPoweredOn = 0xe0000300, kIOMessageSystemWillPowerOn = 0xe0000320, kIOMessageSystemPagingOff = 0xe0000255, kIOMessageSystemWillRestart = 0xe0000310, kIOMessageSystemWillNotSleep = 0xe0000290 };
struct IOService;
typedef IOReturn (*IOServiceInterestHandler)(void *, void *, UInt32, IOService *, void *, vm_size_t);
// Who wants to hear of sleep and waking.
static IOServiceInterestHandler hears;
static void *hearer;
// Who wants to hear of the end.
static IOServiceInterestHandler ends;
static void *ender;
static inline void *registerPrioritySleepWakeInterest(IOServiceInterestHandler h, void *who, void *) { assert(!ends); ends = h; ender = who; return &ends; }
static inline int registerSleepWakeInterest(IOServiceInterestHandler h, void *who, void *) { hears = h; hearer = who; return 1; }
struct IOService { static bool getPMRootDomain() { return true; } virtual ~IOService() {} virtual bool start(IOService *) { return true; } void registerService() {} };

struct Done {};
struct Machine {
    enum Case { Good, Capped, Deaf, NoTable, Skipped, Falls, Lowered, Garbage, DeadCore, OnBattery, Slow, FastDeaf, NoFast, Burst, Sleeps, Refuses, Modes, Early, FallsSaving, FirstDeaf, SleepsSaving } what = Good;
    uint64_t us = 9000000, limit = 0;
    std::string file, trail;
    bool have = false;
    unsigned level[2] = {16, 13}, highest[2] = {0, 0}, rings = 0, sets = 0, raises = 0;
    unsigned before[2] = {16, 13};
    uint64_t changed = 0;           // Slow: a change takes 20 ms
    unsigned written = 0, rungs = 0, ignored = 0;   // the second cluster's own mailbox
    unsigned first = 0, firstRungs = 0; // the first cluster's word, and how often its bell has rung
    std::string firstFile, firstTrail;  // its note
    unsigned mute = 0, refuses = 0;     // calls to other cores that are not taken; messages for the first group's level that are refused, each counted down
    bool firstDeaf = false, firstLies = false;      // it does nothing; it says another level than the one that is set
    void firstRung(unsigned v)
    {
        assert(v == 15 && first < 19);
        ++firstRungs;
        if (firstDeaf) return;
        before[0] = level[0];
        changed = us;
        level[0] = first;
        ++sets;
    }
    bool listens = false;               // the scheduler's call is registered
    void rung(unsigned v)
    {
        assert(v == 15 && written < 18);
        assert(written || cores == 0x3f || listens);        // the lowest level is for cores that rest, and they rest before it is set, or for cores without work
        ++rungs;
        if (what == FastDeaf) return;
        before[1] = level[1];
        changed = us;
        level[1] = written;
        ++sets;
    }
    bool limited[2] = {};           // limits have been set; until then they read 0 and 0
    unsigned chan[0x180 / 4] = {}, load = 5;
    uint64_t idle[12] = {}, idleAt = 9000000;
    uint64_t cores = ~0ull;         // who is given work, as the scheduler was told
    unsigned warmth = 450;          // tenths of a degree
    unsigned shownFrames = 0;
    std::vector<std::string> lines;
    unsigned count(unsigned n) const { return n ? 18 : 19; }
    // The Surface's own table (27.3-0.0.5).
    unsigned khz(unsigned n, unsigned i) const
    {
        static const unsigned table[2][19] = {
            {355200, 902400, 1056000, 1209600, 1363200, 1536000, 1651200, 1785600, 1939200, 2073600, 2227200, 2342400, 2496000, 2630400, 2764800, 2918400, 3072000, 3225600, 3417600},
            {355200, 902400, 1132800, 1382400, 1593600, 1785600, 1996800, 2208000, 2400000, 2611200, 2841600, 3033600, 3225600, 3436800, 3628800, 3801600, 3955200, 4032000}};
        return table[n][i];
    }
    unsigned mhz(unsigned core) const
    {
        const unsigned n = core / 6, at = limited[n] && level[n] > highest[n] ? highest[n] : level[n];
        if (what == Deaf || (what == FirstDeaf && !n)) return 2600;
        const unsigned v = khz(n, what == Slow && us < changed + 20000 ? before[n] : at) / 1000;
        return what == Capped && v > 3300 ? 3300 : v;
    }
    void pass(uint64_t t)
    {
        us += t;
        if (what == OnBattery && us > 12000000) load = 100;
        if (what == Falls || what == FallsSaving) load = us / 1000000 % 2 ? 100 : 5;       // so that levels are asked for
        for (unsigned i = 0; i < 12; ++i) idle[i] += t * 192 / 10 * (100 - (what == Garbage && us > 40000000 ? 900 : cores >> i & 1 ? load : 0)) / 100;
        if (limit && us > limit) throw Done();
    }
    void answer()
    {
        const unsigned h = chan[6], m = h & 0xff, *in = chan + 7;
        assert((h >> 10 & 0xff) == 0x13);
        unsigned out[80] = {}, n = 0, status = 0;
        switch (m) {
        case 0: out[n++] = 0x40000; break;
        case 1: out[n++] = 2 | 2 << 16; out[n++] = 0; out[n++] = 0; out[n++] = 0; break;
        case 3: out[n++] = 0xea000000; out[n++] = 0; out[n++] = khz(in[0], count(in[0]) - 1); out[n++] = count(in[0]) - 1; n += 4; break;
        case 4: {
            const unsigned all = count(in[0]), from = in[1], here = 1;      // however many are left
            assert(from < all);
            if (what == NoTable) break;
            out[n++] = here | (all - from - here) << 16;
            for (unsigned i = from; i < from + here; ++i) { out[n++] = i + 1; out[n++] = 100 * in[0] + i; ++n; out[n++] = khz(in[0], i); out[n++] = i; }
            break; }
        case 5: assert(what == Lowered && chan[5] == 16 && in[0] == 0 && in[1] == 18 && in[2] == 0); highest[0] = in[1]; limited[0] = true; ++raises; break;
        case 6: out[n++] = highest[in[0]]; out[n++] = 0; break;
        case 7: if (!in[0] && refuses && !--refuses) { status = ~1u; break; } if (!in[0]) first = in[1]; if (in[1] >= count(in[0])) status = ~1u; else if (in[0] == 1) ++ignored;      // answered, and nothing happens, as on the Surface
            else { before[0] = level[0]; changed = us; level[0] = in[1]; ++sets; } break;
        case 8: out[n++] = in[0] ? 13 : level[0]; break;
        case 11: {
            assert(chan[5] == 12 && in[0] <= 1 && in[1] == 7);
            if (!in[0]) { for (unsigned w : {5u, 0u, 0x19980118u, 0u, 4u, 0x1998011cu, 0u, 15u, 0u, 0u, 0u}) out[n++] = w; break; }
            // The words that the Surface gave.
            const unsigned words[11] = {5, 0, what == NoFast ? 0x1b980118u : 0x1a980118u, 0, 4, 0x1a98011c, 0, 15, 0, 0, 0};
            for (unsigned w : words) out[n++] = w;
            break; }
        default: assert(!"unknown message");
        }
        chan[7] = status;
        memcpy(chan + 8, out, 4 * n);
        chan[5] = 8 + 4 * n;
        chan[1] = 1;
    }
    const char *has(const char *text) const
    {
        for (auto i = lines.rbegin(); i != lines.rend(); ++i) if (i->find(text) != std::string::npos) return i->c_str();
        return nullptr;
    }
};
static Machine hw;
static void (*passes)(unsigned us);      // the wallpaper (wallpaper.inc) in place of an even load
static void IODelay(unsigned n) { passes ? passes(n) : hw.pass(n); }
static void *IOMallocData(size_t n) { return malloc(n); }
static void IOFreeData(void *p, size_t) { free(p); }
static int onCore = 3;              // the driver's thread is there
// A core that does not take the first call after the first level was set, and does it so many microseconds later, or never (~0). Until then it still has the address.
static struct Late { int core = -1; unsigned after = 0; void (*f)(void *) = nullptr; void *p = nullptr; uint64_t at = 0; bool over = false; } late;
static void IOSleep(unsigned n)
{
    passes ? passes(n * 1000) : hw.pass(uint64_t(n) * 1000);
    if (late.f && hw.us >= late.at) { const auto f = late.f; late.f = nullptr; onCore = late.core; f(late.p); onCore = 3; }
}
struct IOLock { bool held; } static theLocks[8];
static unsigned lockCount;
static IOLock *IOLockAlloc() { return &theLocks[lockCount++ % 8]; }
static void IOLockLock(IOLock *l) { assert(!l->held); l->held = true; }
static void IOLockUnlock(IOLock *l) { assert(l->held); l->held = false; }
volatile uint32_t surface_clock_slow, surface_clock_wanted;
static unsigned bursts, burstFrom, burstTo, burstOther;     // the clocks before and after the second cluster's third core has asked, and the first cluster's
// The scheduler's call (osfmk/arm/machine_routines.h, kern_types.h): only what the driver uses of it.
enum perfcontrol_event { CONTEXT_SWITCH = 1, IDLE = 11, QUANTUM_EXPIRY = 1 };
enum perfcontrol_class_t { PERFCONTROL_CLASS_IDLE = 1, PERFCONTROL_CLASS_BACKGROUND = 4, PERFCONTROL_CLASS_UTILITY = 5, PERFCONTROL_CLASS_UI = 7 };
enum { SCHED_PERFCONTROL_CALLBACKS_VERSION_5 = 5 };
struct perfcontrol_thread_data { uint32_t energy_estimate_nj; perfcontrol_class_t perfctl_class; };
struct perfcontrol_cpu_counters;
typedef void (*sched_perfcontrol_csw_t)(perfcontrol_event, uint32_t, uint64_t, uint32_t, perfcontrol_thread_data *, perfcontrol_thread_data *, perfcontrol_cpu_counters *, uint64_t *);
typedef void (*sched_perfcontrol_state_update_t)(perfcontrol_event, uint32_t, uint64_t, uint32_t, perfcontrol_thread_data *, uint64_t *);
struct sched_perfcontrol_callbacks { unsigned long version; sched_perfcontrol_csw_t csw; sched_perfcontrol_state_update_t state_update; };
static bool listensForBack();        // the driver listens for what threads in the background do, and for nothing else
static sched_perfcontrol_callbacks heard;
static unsigned registered;
static void sched_perfcontrol_register_callbacks(sched_perfcontrol_callbacks *c, unsigned long size) { assert(!size && (!c || (c->version == 5 && c->csw))); heard = c ? *c : sched_perfcontrol_callbacks{}; hw.listens = c; registered += c != nullptr; }
static void thread_wakeup(void *) {}
static uint64_t mach_absolute_time() { return hw.us * 192 / 10; }
static bool PE_parse_boot_argn(const char *, void *, unsigned) { return false; }
static bool ml_set_interrupts_enabled(bool) { return true; }
static int ml_get_cpu_number_local() { return onCore; }
static int ml_get_cpu_count() { return 12; }
static kern_return_t cpu_xcall(int n, void (*f)(void *), void *p);
static uint8_t coreMemory[12][0x600];
extern "C" {
void *processor_array[12];
void recount_processor_usage(void *account, void *, uint64_t *idle)
{
    for (unsigned i = 0; i < 12; ++i) if (account == coreMemory[i] + 0x5b8) { *idle = hw.idle[i]; return; }
    assert(!"not the account of a core");
}
}
namespace surface6 {
static unsigned uptimeMs() { return unsigned(hw.us / 1000); }
struct Evidence { static bool wanted() { return true; } };
template<class T, void (T::*Run)()> bool launch(T *) { return true; }
struct DataVolume { static bool mounted(bool) { return true; } };
struct DataNote {
    static constexpr unsigned size = 8;
    static int read(const char *n, char (&w)[size + 1])
    {
        if (!strcmp(n, "surface-cpu-cache-test.txt")) return ENOENT;        // cache.cpp
        if (!strcmp(n, "surface-cpu-first-test.txt")) { snprintf(w, sizeof(w), "%-8s", hw.firstFile.c_str()); return hw.firstFile.empty() ? ENOENT : 0; }
        assert(!strcmp(n, "surface-cpu-test.txt"));
        if (!hw.have) return ENOENT;
        snprintf(w, sizeof(w), "%-8s", hw.file.c_str());
        return 0;
    }
    static int write(const char *n, const char *t) { if (!strcmp(n, "surface-cpu-cache-test.txt")) return 0; if (!strcmp(n, "surface-cpu-first-test.txt")) { hw.firstFile = t; hw.firstTrail += std::string(t) + std::to_string(hw.firstRungs) + " "; return 0; } hw.file = t; hw.have = true; hw.trail += std::string(t) + " "; return 0; }
};
struct Window {
    volatile uint8_t *data = nullptr;
    uint64_t at = 0;
    bool open(uint64_t a, unsigned size, bool write = false)
    {
        if (a == 0x00100000) { assert(write && size == 0xf4000); return false; }        // the clock controller: unused.cpp
        assert(write == (a == 0x81e08780 || a == 0x19980000 || a == 0x1a980000));
        assert((a == 0x81e08780 && size == 0x180) || (a == 0x19980000 && size == 0x8000) || (a == 0x361c8000 && size == 0x1000) || (a == 0x1a980000 && size == 0x1000) ||
               ((a == 0x0c22c000 || a == 0x0c222000 || a == 0x0c22e000 || a == 0x0c224000) && size == 0x1000));
        at = a;
        data = reinterpret_cast<volatile uint8_t *>(this);
        return true;
    }
    uint32_t get(unsigned off) const
    {
        if (at == 0x81e08780) return hw.chan[off / 4];
        if (at == 0x361c8000) return 0;
        if (at == 0x19980000) { assert(off == 0x118); return hw.firstLies ? hw.first ^ 1 : hw.first; }
        if ((at & 0xff000) == 0x22000 || (at & 0xff000) == 0x24000) return off ? 1u | 0x7fff8u | 1u << 21 : 0x30020000;
        return 1u << 21 | hw.warmth;
    }
    void set(unsigned off, uint32_t v)
    {
        if (at == 0x81e08780) { hw.chan[off / 4] = v; return; }
        if (at == 0x1a980000) {
            assert(off == 0x118 || off == 0x11c);
            if (off == 0x118) hw.written = v;
            else hw.rung(v);
            return;
        }
        assert(at == 0x19980000);
        if (off == 0x118) { hw.first = v; return; }
        if (off == 0x11c) { hw.firstRung(v); return; }
        assert(off == 0x104 && !v);
        ++hw.rings;
        if ((hw.what == Machine::Falls || hw.what == Machine::FallsSaving) && hw.us > 45000000) return;
        hw.answer();
    }
    void close() { data = nullptr; }
};
}
#include "../../platform/Shared.h"
#include "../../platform/TrialNote.h"
#include "../../drivers/cpu/ProcessorCache.h"
#include "../../drivers/cpu/UnusedParts.h"
namespace surface6 {
// The memory's own part has its test in memory.cpp. Here: what it is told.
static unsigned mostNeed;
// What CorePick.h, which is the real one, tells the scheduler.
struct Told { static inline unsigned turns, on, rests; };
struct HeatNote {
    static inline int now = -1;
    static void begin() {}
    static void say(int tenths) { now = tenths; }
};
struct ClockNote {
    static inline unsigned mhz[2], cap[2];
    static void begin() {}
    static void say(unsigned n, unsigned now, unsigned most) { mhz[n] = now; cap[n] = most; }
};
struct InputSign { static constexpr uint32_t bit = 1u << 30; };
struct MemoryClock {
    struct { unsigned at[2]{12, 12}, address[2]{}, unit[2]{}, width[2]{}; } vote{};
    unsigned sets = 0, fails = 0;
    bool begin() { mostNeed = 0; Told::turns = Told::on = Told::rests = 0; return true; }
    void follow(unsigned need, unsigned) { assert(need <= 4032); if (need > mostNeed) mostNeed = need; }
};
static Shared board;
struct PlatformClient {
    bool find(unsigned) { return true; }
    Shared *shared() const { return &board; }
    static inline unsigned size, state, looks;              // of the processors' share, as the cache has it
    bool lookCache(unsigned n, CacheAsk &a) const { assert(n == 1); ++looks; a.why = 0; a.size = size; a.state = state; return true; }
    bool changeCache(CacheAsk::What what, unsigned n, CacheAsk &a) const
    {
        assert(n == 1);
        a.why = hw.what == Machine::Refuses && looks > 1 ? unsigned(CacheAsk::NotDone) : 0;
        if (!a.why && what == CacheAsk::SetUp) size = 0x2800;
        if (!a.why && what == CacheAsk::On) { assert(size); state = 1; }
        a.size = size;
        a.state = state;
        return true;
    }
    void line(const char *format, ...) const
    {
        char t[512];
        va_list ap;
        va_start(ap, format);
        const int n = vsnprintf(t, sizeof(t), format, ap);
        va_end(ap);
        assert(n > 0 && n < 512);
        // The first word of every start; this machine has no clock controller.
        if (hw.lines.empty() && !strcmp(t, "Surface M61 unused there=0 ran=0 off=0 stuck=0\n")) return;
        hw.lines.push_back(t);
        // Saving or performance: the scheduler's call is off before the levels of the mode are set, not a look later.
        if (const char *now = strstr(t, "cpumode at=") ? strstr(t, "now=") : nullptr) assert(now[4] == '0' || (now[4] == '1' && listensForBack()) || !heard.csw);
    }
};
}
enum processor_reason_t : unsigned { REASON_NONE, REASON_CLPC_USER = 7 };
#define SYSCTL_DECL(x) static_assert(true)
// The last but two of what it is given is who serves it, and nobody asks here: floor() in machine_main.inc does.
struct sysctl_oid;
struct sysctl_req { const int *newptr; int got; };
static std::string sysctlSaid;       // the last text
static int SYSCTL_OUT(sysctl_req *r, const int *p, size_t) { r->got = *p; return 0; }
static int SYSCTL_OUT(sysctl_req *, const char *p, size_t n) { assert(n == strlen(p) + 1); sysctlSaid = p; return 0; }
#define SYSCTL_IN(r, p, n) (*(p) = *(r)->newptr, 0)
#define SYSCTL_OID_MANUAL(parent, number, name, ...) static int sysctl__debug_##name
static void sysctl_register_oid(int *) {}
extern "C" void sched_perfcontrol_edge_cpu_rotation_bitmasks_set(uint32_t set, uint64_t preferred, uint64_t avoided)
{
    using surface6::Told;
    assert(!set && ((preferred == 0xfc0 && avoided == 0x3f && hw.cores & 0xfc0) || (!preferred && !avoided)));     // nobody prefers cores that rest
    Told::on = preferred != 0;
    ++Told::turns;
}
extern "C" void sched_perfcontrol_update_recommended_cores_reason(uint64_t cores, processor_reason_t reason, uint32_t flags)
{
    assert((cores == 0x3f || cores == 0xfc0 || cores == ~0ull) && cores != hw.cores && reason == REASON_CLPC_USER && !flags);
    // Who comes back to work has his clock again before.
    for (unsigned n = 0; n < 2; ++n) assert(!(cores >> 6 * n & 0x3f) || hw.cores >> 6 * n & 0x3f || hw.what == Machine::FallsSaving || hw.what == Machine::Falls || hw.mhz(6 * n) >= 2200);
    assert(cores != 0x3f || !surface6::Told::on);
    hw.cores = cores;
    ++surface6::Told::rests;
}
