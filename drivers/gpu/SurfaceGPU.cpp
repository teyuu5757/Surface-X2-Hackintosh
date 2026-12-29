// SPDX-License-Identifier: MIT
// rc29, Surface 2076. The GPU's own service: it starts with the BSD layer, as
// Guoguang's X1EAdrenoProbe does (eaa3489), and does not wait for a display or
// for the journal's volume. The hardware's part is GpuDriver.h.
#include <IOKit/IOLib.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSSymbol.h>
#include <pexpert/pexpert.h>
#include "../../platform/Window.h"
#include "../../platform/Timeline.h"
#include "../../platform/acpi/SamAcpi.h"
#include "../../platform/acpi/TabletAcpi.h"
#include "../../diagnostics/Journal.h"
#include "SurfaceGPU.h"
#include "GpuDriver.h"

namespace m7 {
static Broker *shared;

bool makeBroker()
{
    if (shared) return true;
    auto *b=static_cast<Broker *>(IOMallocZero(sizeof(Broker)));
    if (!b) return false;
    new (Emplace{b}) Broker();
    b->trace.data=IONewZero(PresentationLog::Data,1);
    if (b->trace.data) b->trace.data->stalls=IONewZero(Stalls,1);
    if (b->trace.data) b->trace.data->pointer.pace=IONewZero(PointerPace,1);
    b->trace.stamp=[]() -> unsigned {
        uint64_t t,ns;
        clock_get_uptime(&t);
        absolutetime_to_nanoseconds(t,&ns);
        return unsigned(ns/1000);
    };
    b->rest=[](unsigned us) {
        if (us<1000) IODelay(us);
        else IOSleep(us/1000);
    };
    // rc18: known before the display's family starts, which may send the first
    // power notice at once. rc17 learnt of the native route only after that.
    unsigned route=0;
    if (PE_parse_boot_argn("m7-native",&route,sizeof(route)) && (route==1 || route==2)) b->route();
#ifdef SURFACE_TURNIP
    b->drawn=turnip::drawn;
#endif
    shared=b;
    return true;
}
Broker &broker() {return *shared;}

// Recheck the exact console descriptor, including every physical span. Never
// derive a DMA destination from a swap, a client or a boot argument.
uint64_t consoleFrame()
{
    PE_Video video={};
    auto *platform=IOService::getPlatform();
    if (!platform || platform->getConsoleInfo(&video)!=kIOReturnSuccess) return 0;
    const uint64_t base=video.v_baseAddr&~3ull;
    if (video.v_depth!=32 || video.v_width!=panelWidth || video.v_height!=panelHeight || video.v_rowBytes!=packedRow ||
        base<0x40000000 || base>(1ull<<36)-panelBytes) return 0;
    auto *memory=IOMemoryDescriptor::withPhysicalAddress(base,panelBytes,kIODirectionOut);
    if (!memory) return 0;
    unsigned offset=0;
    while (memory->getLength()==panelBytes && offset<panelBytes) {
        IOByteCount length=0;
        if (memory->getPhysicalSegment(offset,&length,kIOMemoryMapperNone)!=base+offset ||
            !length || length>panelBytes-offset || (length&4095)) break;
        offset+=unsigned(length);
    }
    memory->release();
    return offset==panelBytes ? base:0;
}
} // namespace m7

class SurfaceGPU : public IOService {
    OSDeclareDefaultStructors(SurfaceGPU)
public:
    bool start(IOService *) override;
    using IOService::callPlatformFunction;
    IOReturn callPlatformFunction(const OSSymbol *,bool,void *,void *,void *,void *) override;
private:
    static void worker(void *,wait_result_t);
    unsigned began;
};
OSDefineMetaClassAndStructors(SurfaceGPU,IOService)

bool SurfaceGPU::start(IOService *provider)
{
    if (!m7::makeBroker() || !IOService::start(provider)) return false;
    // The display's driver finds the same, whichever is first.
    m7::broker().console=m7::consoleFrame();
    began=surface6::uptimeMs();
    thread_t t;
    retain();
    if (kernel_thread_start(worker,this,&t)==KERN_SUCCESS) thread_deallocate(t);
    else {
        release();
        IOLog("Surface GPU worker unavailable, CPU desktop retained\n");
    }
    registerService();
    return true;
}

IOReturn SurfaceGPU::callPlatformFunction(const OSSymbol *name,bool wait,void *task,void *security,void *props,void *client)
{
#ifdef SURFACE_TURNIP
    // 27.3-0.0.16: a program opens the GPU on the other route (drivers/gpu/turnip). The accelerator (X1ECpuMetal.cpp), which
    // IOKit asks, passes what it was asked.
    if (name && name->isEqualTo("SurfaceTurnipClient")) {
        if (!task || security || props || client || isInactive()) return kIOReturnBadArgument;
        // 27.3-0.0.20: the driver of the system's own device. WindowServer asks for it once, and a Mac without one has no desktop:
        // whoever comes while the GPU starts waits for it. It took 9.5 s from power-on on the Surface.
        while (!turnip::running() && m7::Broker::read(m7::broker().otherRoute)!=2 && surface6::uptimeMs()<60000 && !isInactive())
            IOSleep(5);
        return IOReturn(turnip::client(*static_cast<const turnip::Open *>(task)));
    }
#endif
    if (!name || !name->isEqualTo("SurfaceMetalBroker"))
        return IOService::callPlatformFunction(name,wait,task,security,props,client);
    // This service owns the worker and buffers. The accelerator owns its
    // IOUserClient. Only this in-kernel call returns a broker reference.
    if (!task || !client || security || props || isInactive()) return kIOReturnNotReady;
    *static_cast<m7::Broker **>(client)=&m7::broker();
    return kIOReturnSuccess;
}

void SurfaceGPU::worker(void *arg,wait_result_t)
{
    auto *self=static_cast<SurfaceGPU *>(arg);
    auto &b=m7::broker();
    while (!self->isInactive()) {
        auto *gpu=IONewZero(m7::Device,1);
        if (!gpu) break;
        unsigned board=0;
        gpu->display=PE_parse_boot_argn("m6-board",&board,sizeof(board)) && M6Has(board,M6_DISPLAY);
        gpu->broker=&b;
        gpu->began=self->began;
        gpu->owner=self;
        gpu->start();
        gpu->finish();
        bool clean=gpu->cleanStop;
        IODelete(gpu,m7::Device,1);
        if (!clean || m7::Broker::read(b.state)!=m7::Broker::Closed) break;
        // A periodic clock redraw alone cannot keep GX powered. Wake for
        // repeated activity, never after an uncertain drain or MMU restore.
        unsigned base=m7::Broker::read(b.demand);
        for (unsigned i=0;!self->isInactive() && !m7::Broker::read(b.terminating);i++) {
            IOSleep(100);
            unsigned current=m7::Broker::read(b.demand);
            // Only rearm a cleanly exhausted or suspended service on
            // genuine display demand. Never schedule a synthetic wake.
            if (!m7::Broker::read(b.suspended) && current-base>=2) break;
            if (i%5==4 || m7::Broker::read(b.suspended)) base=current;
        }
        if (self->isInactive() || m7::Broker::read(b.terminating) || !b.rearm()) break;
    }
    self->release();
    thread_terminate(current_thread());
}
