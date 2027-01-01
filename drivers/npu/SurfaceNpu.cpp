// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Surface 2076 only. The NPU's owner: it starts the NPU's processor, opens the link, asks it once what it can do, listens to its wishes, and then
// lets programs in (NpuDoor.h).
//
// The firmware is the machine owner's, from Microsoft's driver package, and is read from the Data volume (platform/DataFile.h). Without it this
// driver does nothing. It is switched off by surface-npu=0 in the start arguments, and by itself for one start after a start that broke off (Trail).
//
// It begins as soon as the Data volume is there, since 27.3-0.9.54. Before, it waited until 90 seconds after the system's start: Guoguang's Yoga restarted
// by itself within a minute of the desktop when its NPU was started right after it, three times, and not once in three starts with the NPU a minute later
// (docs/zh-CN/npu.md, eb4b443); the reason was not found. Here a start counts as good when the system has lived with the NPU for a minute, or when it ends
// in good order before that: then the service says so while there is still a disk to write it on (sysctl debug.surface_npu_end).
//
// Just before the NPU it offers the system a neural engine (AneDoor.h), if the owner has installed the service that
// answers for it: the file "neural-engine" in the owner's folder says so (installer/internal/ane.sh). surface-ane=0 in the start arguments hides it, and
// a start that broke off within a minute of it is followed by one without it (Trail).
//
// At the end of the system the processor is left as it is and nobody talks to it any more, as with Linux: the restart ends it. One with an open
// link that is stopped takes the machine with it (AdspStart.h).
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <sys/sysctl.h>
#include "../../platform/DataFile.h"
#include "../../platform/DataNote.h"
#include "../../platform/Evidence.h"
#include "../../platform/QuietPace.h"
#include "../../platform/Version.h"
#include "AneBoard.h"
#include "AneDoor.h"
#include "NpuDoor.h"
#include "NpuListener.h"

surface12::NpuHost surface12::npuHost;
surface12::AneHost surface12::aneHost;
namespace {
using Board = surface12::NpuBoard;
using Dsp = surface12::NpuStart<Board>;
using Link = surface12::NpuLink<Board>;
using Calls = surface12::NpuCalls<Board>;
using Begin = surface12::NpuBegin<Board>;
using Listener = surface12::NpuListener<Board, surface12::NpuFiles>;
using surface12::NpuAbilities;
constexpr const char *engine = "neural-engine", *aneNote = "surface-ane-" SURFACE_VERSION ".txt", *npuNote = "surface-npu-" SURFACE_VERSION ".txt", *files[2] = {"cdsp_dtbs.elf", "qccdsp8480.mbn"};
constexpr uint32_t places = 1u << Board::Smem | 1u << Board::Mutex | 1u << Board::Ipcc | 1u << Board::Rsc | 1u << Board::CmdDb | 1u << Board::Smmu;
constexpr uint32_t arena = 2u << 20;            // tables, headers, and what it may reach
constexpr uint64_t proven = 60000;              // milliseconds of running until the start counts as good

// Everything that is too large for a stack, made once.
struct Parts {
    Board board;
    Dsp dsp{board};
    Link link{dsp};
    Calls calls{link};
    surface12::NpuSpace<Board> space{board};            // of the processor's own part
    surface12::NpuFiles shelf;
    Listener listener{calls, shelf};
    surface12::NpuSlot first;
    NpuAbilities can;
    uint32_t words[16384];
};
template<class T, class... A> T *make(A &&...a) { void *p = IOMallocZero(sizeof(T)); return p ? new (p) T{static_cast<A &&>(a)...} : nullptr; }
} // namespace

class SurfaceNpu : public IOService {
    OSDeclareDefaultStructors(SurfaceNpu)
public:
    bool start(IOService *provider) override;
    void run();
    void listen();
    void good();
private:
    int begin();
    bool offer();
    static void hide();
    void settle();
    template<class T> bool show();
    void refused(const char *name, uint32_t why, uint64_t far, unsigned base);
    void trouble();
    void loop();
    static void mark(void *self, const char *what) { if (!__atomic_load_n(&static_cast<SurfaceNpu *>(self)->noted, __ATOMIC_ACQUIRE)) surface8::Trail{npuNote}.step(what); }
    static void open(void *self);
    static void speed(void *self, bool on);
    static IOReturn ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t);
    Parts *p;
    Dsp::Stream *own;
    Board::Pages memory;            // of the processor's own part
    uint64_t memoryAt;
    IOLock *votes;
    X1ECdspNpu *door;
    int32_t result;
    bool closing, closed, listening, offered, begun, noted;
};
OSDefineMetaClassAndStructors(SurfaceNpu, IOService)

// The neural engine that programs see, and the door of the service that answers for it.
template<class T> bool SurfaceNpu::show()
{
    auto *s = OSTypeAlloc(T);
    if (!s || !s->init() || !s->attach(this)) { OSSafeReleaseNULL(s); return false; }
    if (!s->start(this)) { s->detach(this); s->release(); return false; }
    s->registerService();
    return true;                        // for good
}
// Programs believe the device tree (MobileGestalt), where the engine always has an entry (installer/desktop.py): without a service it has to go.
void SurfaceNpu::hide()
{
    OSDictionary *m = IOService::nameMatching("ane");
    IOService *entry = m ? IOService::waitForMatchingService(m, 1000000000ULL) : nullptr;
    OSSafeReleaseNULL(m);
    if (!entry) return;
    entry->detachAll(gIODTPlane);
    (void)entry->terminate();
    entry->release();
}
bool SurfaceNpu::offer()
{
    unsigned v = 1;
    surface6::DataFile there;
    if ((PE_parse_boot_argn("surface-ane", &v, sizeof(v)) && !v) || there.open(engine)) return false;
    there.close();
    if (!surface8::Trail{aneNote}.may()) { p->board.say("ane open=skipped\n"); return false; }
    __atomic_store_n(&offered, true, __ATOMIC_RELEASE);
    surface8::Trail{aneNote}.step("open");
    surface12::aneHost.queue = make<surface12::Ane>(p->board);
    if (!surface12::aneHost.queue || !surface12::aneHost.queue->gate.l) return false;
    const bool all = show<X1EAneTunnel>() && show<ANEDriver>() && show<H11ANEIn>();
    p->board.say("ane open=%d ms=%u\n", all, surface6::uptimeMs());
    return all;
}

// The system has lived with the NPU and with the engine that it sees for a minute, or ends in good order: what they have on the disk is taken back.
void SurfaceNpu::good()
{
    if (__atomic_exchange_n(&noted, true, __ATOMIC_ACQ_REL)) return;
    if (__atomic_load_n(&begun, __ATOMIC_ACQUIRE)) surface8::Trail{npuNote}.good();
    if (__atomic_load_n(&offered, __ATOMIC_ACQUIRE)) surface8::Trail{aneNote}.good();
}
// Without an NPU: the engine alone has its minute.
void SurfaceNpu::settle()
{
    for (unsigned i = 0; i < 240 && !__atomic_load_n(&closing, __ATOMIC_ACQUIRE); ++i) IOSleep(250);
    if (!__atomic_load_n(&closing, __ATOMIC_ACQUIRE) && !__atomic_exchange_n(&noted, true, __ATOMIC_ACQ_REL) && offered) surface8::Trail{aneNote}.good();
}

int SurfaceNpu::begin()
{
    auto &b = p->board;
    if (!b.open(places, arena)) return -1;
    b.talks = true;
    if (!surface8::Trail::wait()) return -2;
    if (!offer()) hide();
    if (b.image[0].open(files[0]) || b.image[1].open(files[1])) return -3;
    if (__atomic_load_n(&closing, __ATOMIC_ACQUIRE)) return -5;
    if (!surface8::Trail{npuNote}.may()) return -4;
    __atomic_store_n(&begun, true, __ATOMIC_RELEASE);
    const auto tables = b.memory(Dsp::tablePages * 4096);
    memory = Board::pages(Listener::memoryBytes, true);
    if (!tables.data || !memory.valid() || !p->calls.gate.l) return -6;
    own = make<Dsp::Stream>(p->dsp.registers, reinterpret_cast<volatile uint64_t *>(tables.data), tables.at, Dsp::tablePages);
    if (!own) return -6;
    int rc = Begin::run(p->dsp, p->link, *own, p->words, mark, this);
    if (rc) return rc;
    mark(this, "asks");
    if ((rc = p->space.open(Listener::client)) || (rc = p->space.put(memory, Listener::memoryBytes, memoryAt))) return rc;
    p->first.data = memory.data;
    p->first.at = memoryAt;
    p->first.bytes = Listener::memoryBytes;
    return p->can.ask(p->calls, p->first, result);
}

// What the SMMU has not let through.
void SurfaceNpu::refused(const char *name, uint32_t why, uint64_t far, unsigned base)
{
    if (why) p->board.say("npu %s refused=%x at=%llx syndrome=%x\n", name, why, far, p->board.get(Board::Smmu, base + 0x68));
}
void SurfaceNpu::trouble()
{
    uint64_t far = 0;
    if (own) { refused("processor", own->fault(far), far, own->base()); own->forgive(); }
    refused("part", p->space.fault(far), far, p->space.way.base());
    p->space.way.forgive();
}

// The door, once the NPU's processor has said what it can do and its wishes are heard.
void SurfaceNpu::open(void *self)
{
    auto &n = *static_cast<SurfaceNpu *>(self);
    auto &h = surface12::npuHost;
    h.calls = &n.p->calls;
    h.next = 100;
    h.self = self;
    h.speed = speed;
    auto *d = OSTypeAlloc(X1ECdspNpu);
    if (!d || !d->init() || !d->attach(&n)) { OSSafeReleaseNULL(d); return; }
    if (!d->start(&n)) { d->detach(&n); d->release(); return; }
    n.door = d;
    __atomic_store_n(&h.ready, true, __ATOMIC_RELEASE);
    d->registerService();
    n.p->board.say("npu open=1 ms=%u\n", surface6::uptimeMs());
}
void SurfaceNpu::listen()
{
    auto &l = p->listener;
    l.run(memory.data, memoryAt, open, this);
    p->board.say("npu listener step=%u why=%d result=%x wishes=%u files=%u missed=%u %s\n", l.step, l.why, unsigned(l.result), l.wishes, l.opened, l.misses, l.missed);
}
// While a program wants it: the NPU's rail and its way to the memory at their highest, which it asks for itself only as far as it thinks it needs.
void SurfaceNpu::speed(void *self, bool on)
{
    auto &n = *static_cast<SurfaceNpu *>(self);
    IOLockLock(n.votes);
    if (on == (surface12::npuHost.hungry != 0)) (void)n.p->dsp.vote(on);
    IOLockUnlock(n.votes);
}

void SurfaceNpu::loop()
{
    auto &b = p->board;
    auto &h = surface12::npuHost;
    const auto ms = [] { return surface6::uptimeUs() / 1000; };      // all its bits: in 32 the next report never came after 49.7 days
    const uint64_t from = ms();
    uint64_t next = from + proven;
    // No note at the end of the system from here: the disk may be gone by then.
    surface6::QuietPace quiet{10, 10, 100, 1000, 2000};
    uint64_t asked = 0;
    while (!__atomic_load_n(&closing, __ATOMIC_ACQUIRE)) {
        if (const int rc = p->calls.look()) {
            char text[120];
            p->dsp.reason(text, sizeof(text));
            b.say("npu ended=%d reason=%s\n", rc, text);
            trouble();
            return;
        }
        const uint64_t now = ms();
        if (now >= next) {
            good();
            const auto &l = p->listener;
            b.say("npu up=%llu state=%x calls=%llu programs=%u,%u late=%u odd=%u left=%u wishes=%u files=%u missed=%u outside=%u\n", (now - from) / 1000, p->dsp.value,
                  p->calls.made, h.open, h.next - 100, p->calls.late, p->calls.odd, p->calls.left, l.wishes, l.opened, l.misses, b.outside);
            if (const auto *q = surface12::aneHost.queue)
                b.say("ane services=%u asked=%llu answered=%llu late=%llu lost=%llu strange=%u\n", q->served, q->asked, q->answered, q->late, q->lost, surface12::aneHost.strange);
            trouble();
            next = now + 600000;
        }
        // Those who wait for an answer look for it themselves; this is for the NPU's own wishes in between. 27.3-0.9.20: a program that has the NPU open
        // and asks nothing of it for two seconds is no reason to look oftener; the system's own service has it open all day.
        const uint64_t made = p->calls.made;
        const unsigned rest = quiet.rest(unsigned(now), h.open && made != asked);
        asked = made;
        IOSleep(h.open ? rest : 100);
    }
}

void SurfaceNpu::run()
{
    if (!(p = make<Parts>())) return;
    if (getPMRootDomain()) (void)registerPrioritySleepWakeInterest(&SurfaceNpu::ending, this, nullptr);
    auto &b = p->board;
    const int rc = begin();
    if (rc == -1 || rc == -2) hide();           // it has not come to offer()
    for (auto &f : b.image) f.close();
    b.say("npu ready=%d result=%x memory=%u ms=%u\n", rc, unsigned(result), b.used, surface6::uptimeMs());
    if (rc) {
        char text[120];
        if (own) { p->dsp.reason(text, sizeof(text)); b.say("npu stopped=%s\n", text); }
        trouble();
        // One that has not begun to talk can be stopped at once.
        if (own && !p->dsp.running) {
            p->dsp.stop();
            if (!p->dsp.loaded[0] && !p->dsp.loaded[1]) { b.alone(true); own->close(); b.alone(false); surface8::Trail{npuNote}.good(); }
        }
    } else {
        const auto &can = p->can.words;
        b.say("npu generation=%x vectors=%u matrix=%u,%u vtcm=%u*%u unsigned=%u\n", can[NpuAbilities::Generation], can[NpuAbilities::Vectors128], can[NpuAbilities::MatrixDepth],
              can[NpuAbilities::MatrixSpatial], can[NpuAbilities::VtcmCount], can[NpuAbilities::VtcmPage], can[NpuAbilities::Unsigned]);
        setProperty("Generation", can[NpuAbilities::Generation], 32);
        setProperty("Abilities", p->can.words, 32 * sizeof(uint32_t));
        listening = surface6::launch<SurfaceNpu, &SurfaceNpu::listen>(this);
    }
    if (p->dsp.running) loop();
    p->calls.stop();
    settle();
    __atomic_store_n(&closed, true, __ATOMIC_RELEASE);
}

IOReturn SurfaceNpu::ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t)
{
    if (message != kIOMessageSystemWillPowerOff && message != kIOMessageSystemWillRestart) return kIOReturnSuccess;
    auto *d = static_cast<SurfaceNpu *>(self);
    __atomic_store_n(&d->closing, true, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < 6000 && !__atomic_load_n(&d->closed, __ATOMIC_ACQUIRE); ++i) IOSleep(1);
    return kIOReturnSuccess;
}

// Said by the service when it is told to end (drivers/npu/user/patches/0005).
static SurfaceNpu *theNpu;
static int npuEnd(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    if (auto *d = __atomic_load_n(&theNpu, __ATOMIC_ACQUIRE); d && req->newptr) d->good();
    return 0;
}
SYSCTL_DECL(_debug);
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_npu_end, CTLTYPE_INT | CTLFLAG_WR | CTLFLAG_LOCKED, nullptr, 0, npuEnd, "I", "NPU: the system ends in good order");
bool SurfaceNpu::start(IOService *provider)
{
    unsigned v = 1;
    if ((PE_parse_boot_argn("surface-npu", &v, sizeof(v)) && !v) || !IOService::start(provider)) { hide(); return false; }
    if (!(votes = IOLockAlloc())) return false;
    __atomic_store_n(&theNpu, this, __ATOMIC_RELEASE);
    sysctl_register_oid(&sysctl__debug_surface_npu_end);
    return surface6::launch<SurfaceNpu, &SurfaceNpu::run>(this);
}

extern "C" kern_return_t surface_npu_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_npu_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
