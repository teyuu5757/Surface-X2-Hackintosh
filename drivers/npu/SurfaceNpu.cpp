// SPDX-License-Identifier: BSD-2-Clause-Patent
// Surface 2076 only. The NPU's owner. First stage: it starts the NPU's processor, opens the link, and asks it once what it can do; the answer goes
// to the journal and to this driver's properties. No program can use the NPU yet.
//
// The firmware is the machine owner's, from Microsoft's driver package, and is read from the Data volume (platform/DataFile.h). Without it this
// driver does nothing. It is switched off by surface-npu=0 in the start arguments, and by itself for one start after a start that broke off (Trail).
//
// It begins 90 seconds after the system. Guoguang's Yoga restarted by itself within a minute of the desktop when its NPU was started right after it, three
// times, and not once in three starts with the NPU a minute later (docs/zh-CN/npu.md, eb4b443); the reason was not found.
//
// At the end of the system the processor is left as it is and nobody talks to it any more, as with Linux: the restart ends it. One with an open
// link that is stopped takes the machine with it (AdspStart.h).
#include <IOKit/IOLib.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IOService.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include "../../platform/DataFile.h"
#include "../../platform/DataNote.h"
#include "../../platform/Evidence.h"
#include "../../platform/HardBoard.h"
#include "../../platform/Version.h"
#include "NpuLink.h"

inline void *operator new(size_t, void *p) noexcept { return p; }
namespace {
struct Board : surface8::HardBoard {
    static constexpr uint32_t workBytes = 256 * 1024;
    uint8_t scratch[workBytes];
    uint8_t *work() { return scratch; }
    surface6::DataFile image[2];
    int read(unsigned i, uint64_t at, void *to, size_t n) const { return image[i].read(at, to, n); }
    uint64_t size(unsigned i) const { return image[i].bytes; }
};
using Dsp = surface12::NpuStart<Board>;
using Link = surface12::NpuLink<Board>;
using Begin = surface12::NpuBegin<Board>;
constexpr const char *npuNote = "surface-npu-" SURFACE_VERSION ".txt", *files[2] = {"cdsp_dtbs.elf", "qccdsp8480.mbn"};
constexpr uint32_t places = 1u << Board::Smem | 1u << Board::Mutex | 1u << Board::Ipcc | 1u << Board::Rsc | 1u << Board::CmdDb | 1u << Board::Smmu;
constexpr uint32_t arena = 2u << 20;            // tables, headers, what it may reach, and the memory of a call
constexpr uint64_t after = 90000, proven = 60000;       // milliseconds since the system's start; and of running until the start counts as good

// Everything that is too large for a stack, made once.
struct Parts {
    Board board;
    Dsp dsp{board};
    Link talk{dsp};
    uint32_t words[16384], can[Link::Abilities];
};
template<class T, class... A> T *make(A &&...a) { void *p = IOMallocZero(sizeof(T)); return p ? new (p) T{static_cast<A &&>(a)...} : nullptr; }
} // namespace

class SurfaceNpu : public IOService {
    OSDeclareDefaultStructors(SurfaceNpu)
public:
    bool start(IOService *provider) override;
    void run();
private:
    int begin();
    void refused(const char *name, Dsp::Stream *s);
    void loop();
    static void mark(void *, const char *what) { surface8::Trail{npuNote}.step(what); }
    static IOReturn ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t);
    Parts *p;
    Dsp::Stream *own, *mine;
    int32_t result;
    bool closing, closed;
};
OSDefineMetaClassAndStructors(SurfaceNpu, IOService)

bool SurfaceNpu::start(IOService *provider)
{
    unsigned v = 1;
    if ((PE_parse_boot_argn("surface-npu", &v, sizeof(v)) && !v) || !IOService::start(provider)) return false;
    return surface6::launch<SurfaceNpu, &SurfaceNpu::run>(this);
}

int SurfaceNpu::begin()
{
    auto &b = p->board;
    // The memory in one piece early, while there is some; the rest when the system has settled.
    if (!b.open(places, arena)) return -1;
    b.talks = true;
    if (!surface8::Trail::wait()) return -2;
    if (b.image[0].open(files[0]) || b.image[1].open(files[1])) return -3;
    while (surface6::uptimeMs() < after && !__atomic_load_n(&closing, __ATOMIC_ACQUIRE)) IOSleep(250);
    if (__atomic_load_n(&closing, __ATOMIC_ACQUIRE)) return -5;
    if (!surface8::Trail{npuNote}.may()) return -4;
    const auto tables = b.memory(Dsp::tablePages * 4096), few = b.memory(Link::sessionPages * 4096), memory = b.memory(Link::room);
    if (!memory.data) return -6;
    own = make<Dsp::Stream>(p->dsp.registers, reinterpret_cast<volatile uint64_t *>(tables.data), tables.at, Dsp::tablePages);
    mine = make<Dsp::Stream>(p->dsp.registers, reinterpret_cast<volatile uint64_t *>(few.data), few.at, Link::sessionPages);
    if (!own || !mine) return -6;
    return Begin::run(p->dsp, p->talk, *own, *mine, memory, p->words, p->can, &result, mark, this);
}

// What the SMMU has not let through.
void SurfaceNpu::refused(const char *name, Dsp::Stream *s)
{
    auto &b = p->board;
    uint64_t far = 0;
    const uint32_t why = s ? s->fault(far) : 0;
    if (!why) return;
    b.say("npu %s refused=%x at=%llx syndrome=%x\n", name, why, far, b.get(Board::Smmu, s->base() + 0x68));
    s->forgive();
}

void SurfaceNpu::loop()
{
    auto &b = p->board;
    const uint64_t from = surface6::uptimeMs();
    uint64_t next = from + proven;
    bool noted = false;             // no note at the end of the system: the disk may be gone by then
    while (!__atomic_load_n(&closing, __ATOMIC_ACQUIRE)) {
        if (const int rc = p->talk.poll()) {
            char text[120];
            p->dsp.reason(text, sizeof(text));
            b.say("npu ended=%d reason=%s\n", rc, text);
            refused("processor", own);
            refused("session", mine);
            return;
        }
        const uint64_t now = surface6::uptimeMs();
        if (now >= next) {
            if (!noted) { noted = true; surface8::Trail{npuNote}.good(); }
            b.say("npu up=%llu state=%x messages=%u,%u odd=%u unknown=%s outside=%u\n", (now - from) / 1000, p->dsp.value, p->talk.glink.rx_messages, p->talk.glink.tx_messages,
                  p->talk.odd, p->talk.glink.last_unknown, b.outside);
            refused("processor", own);
            refused("session", mine);
            next = now + 600000;
        }
        IOSleep(100);
    }
}

void SurfaceNpu::run()
{
    if (!(p = make<Parts>())) return;
    if (getPMRootDomain()) (void)registerPrioritySleepWakeInterest(&SurfaceNpu::ending, this, nullptr);
    auto &b = p->board;
    const int rc = begin();
    for (auto &f : b.image) f.close();
    b.say("npu ready=%d result=%x memory=%u ms=%u\n", rc, unsigned(result), b.used, surface6::uptimeMs());
    if (rc) {
        char text[120];
        if (own) { p->dsp.reason(text, sizeof(text)); b.say("npu stopped=%s\n", text); }
        refused("processor", own);
        refused("session", mine);
        // One that has not begun to talk can be stopped at once.
        if (own && !p->dsp.running) {
            p->dsp.stop();
            if (!p->dsp.loaded[0] && !p->dsp.loaded[1]) { b.alone(true); own->close(); b.alone(false); surface8::Trail{npuNote}.good(); }
        }
    } else {
        const auto &can = p->can;
        b.say("npu generation=%x vectors=%u matrix=%u,%u vtcm=%u*%u unsigned=%u\n", can[Link::Generation], can[Link::Vectors128], can[Link::MatrixDepth],
              can[Link::MatrixSpatial], can[Link::VtcmCount], can[Link::VtcmPage], can[Link::Unsigned]);
        setProperty("Generation", can[Link::Generation], 32);
        setProperty("Abilities", p->can, 32 * sizeof(uint32_t));
    }
    if (p->dsp.running) loop();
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

extern "C" kern_return_t surface_npu_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_npu_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
