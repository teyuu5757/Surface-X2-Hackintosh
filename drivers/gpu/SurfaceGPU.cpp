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
#include <sys/errno.h>
#include <sys/sysctl.h>
#include "../../platform/Window.h"
#include "../../platform/Timeline.h"
#include "../../platform/acpi/SamAcpi.h"
#include "../../platform/acpi/TabletAcpi.h"
#include "../../diagnostics/Journal.h"
#include "SurfaceGPU.h"
#include "GpuDriver.h"

// debug.surface_gpu_interrupt. Reading: 1 the GPU's interrupt says when a job has ended, 0 the driver looks every millisecond, 2 the interrupt is being
// tried and not relied on yet, -1 it is not to be had in this start. Root may write 0 or 1, to compare the two with the desktop on the screen.
static int interruptSwitch(struct sysctl_oid *,void *,int,struct sysctl_req *req)
{
    const int now=__atomic_load_n(&m7::lineNow,__ATOMIC_ACQUIRE);
    int wanted=0,err=SYSCTL_OUT(req,&now,sizeof(now));
    if (err || !req->newptr) return err;
    if ((err=SYSCTL_IN(req,&wanted,sizeof(wanted)))) return err;
    if (wanted!=0 && wanted!=1) return EINVAL;
    __atomic_store_n(&m7::lineWish,unsigned(wanted),__ATOMIC_RELEASE);
    return 0;
}
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_interrupt,CTLTYPE_INT|CTLFLAG_RW|CTLFLAG_LOCKED,nullptr,0,interruptSwitch,"I","Surface GPU: finished work by interrupt");

// debug.surface_gpu_cache, _prefetch and _far (FarMemory.h). Reading tells how it is, -1: refused. Root may ask; the GPU's service thread does it as soon
// as the GPU has no work.
static int farSwitch(struct sysctl_oid *,void *arg,int most,struct sysctl_req *req)
{
    const bool cache=arg==&m7::cacheWish;
    const int now=__atomic_load_n(cache ? &m7::cacheNow:&m7::prefetchNow,__ATOMIC_ACQUIRE);
    int wanted=0,err=SYSCTL_OUT(req,&now,sizeof(now));
    if (err || !req->newptr) return err;
    if ((err=SYSCTL_IN(req,&wanted,sizeof(wanted)))) return err;
    if (wanted<0 || wanted>most) return EINVAL;
    __atomic_store_n(static_cast<unsigned *>(arg),unsigned(wanted),__ATOMIC_RELEASE);
    return 0;
}
static int farSeen(struct sysctl_oid *,void *,int,struct sysctl_req *req)
{
    char text[4]={};
    int err=SYSCTL_OUT(req,m7::farText,strnlen(m7::farText,sizeof(m7::farText)-1)+1);
    if (err || !req->newptr) return err;
    if (!req->newlen || req->newlen>=sizeof(text)) return EINVAL;
    if ((err=SYSCTL_IN(req,text,req->newlen))) return err;
    const unsigned number=m7::farNumber(text);
    if (!number) return EINVAL;
    __atomic_store_n(&m7::farLook,((__atomic_load_n(&m7::farLook,__ATOMIC_ACQUIRE)>>8)+1)<<8|number,__ATOMIC_RELEASE);
    return 0;
}
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_cache,CTLTYPE_INT|CTLFLAG_RW|CTLFLAG_LOCKED,&m7::cacheWish,2,farSwitch,"I","Surface GPU: 1 its share of the system cache, 2 its page walker's too");
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_prefetch,CTLTYPE_INT|CTLFLAG_RW|CTLFLAG_LOCKED,&m7::prefetchWish,1,farSwitch,"I","Surface GPU: its SMMU reads page tables ahead");
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_far,CTLTYPE_STRING|CTLFLAG_RW|CTLFLAG_LOCKED,nullptr,0,farSeen,"A","Surface GPU: the last step for its system cache and prefetch; a number reads that one register");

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
    b->drawn=turnip::drawn;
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

// debug.surface_gpu_most (GpuDriver.h): a limit for the clock, for measuring. The rule takes it at the end of the window that is running, 50 ms later at the
// most while the GPU has work.
static int mostSwitch(struct sysctl_oid *,void *,int,struct sysctl_req *req)
{
    const int now=int(__atomic_load_n(&m7::mostWish,__ATOMIC_ACQUIRE));
    int wanted=0,err=SYSCTL_OUT(req,&now,sizeof(now));
    if (err || !req->newptr) return err;
    if ((err=SYSCTL_IN(req,&wanted,sizeof(wanted)))) return err;
    if (wanted<1 || wanted>9) return EINVAL;
    __atomic_store_n(&m7::mostWish,unsigned(wanted),__ATOMIC_RELEASE);
    return 0;
}
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_most,CTLTYPE_INT|CTLFLAG_RW|CTLFLAG_LOCKED,nullptr,0,mostSwitch,"I","Surface GPU: the highest row of its clock, 1 to 9");

// debug.surface_gpu_ease (GpuEase.h): in the balanced mode the highest clock only while something needs it. 0, off; 50 to 150, on, and how many percent of their time the pictures may take.
static int easeSwitch(struct sysctl_oid *,void *,int,struct sysctl_req *req)
{
    const int now=int(__atomic_load_n(&m7::easeWish,__ATOMIC_ACQUIRE));
    int wanted=0,err=SYSCTL_OUT(req,&now,sizeof(now));
    if (err || !req->newptr) return err;
    if ((err=SYSCTL_IN(req,&wanted,sizeof(wanted)))) return err;
    if (wanted && (wanted<int(m7::Ease::least) || wanted>int(m7::Ease::highest))) return EINVAL;
    __atomic_store_n(&m7::easeWish,unsigned(wanted),__ATOMIC_RELEASE);
    return 0;
}
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_ease,CTLTYPE_INT|CTLFLAG_RW|CTLFLAG_LOCKED,nullptr,0,easeSwitch,"I","Surface GPU: the clock by need in the balanced mode, the percent of their time that pictures may take, or 0");

// debug.surface_gpu_off (GpuOff.h): the GPU may switch itself off when it has had nothing to do for so many microseconds, 100 to 20000. 1: a rehearsal, in which it stays on and accesses without a vote are only
// counted. 2: while the display is dark and nobody has a job for it, it is taken down as a whole. 0: it never does.
// 300 after every start since 27.3-1.1.19: behind a rehearsal of its own, and not in the performance mode. What is written here counts at once and without one. The start argument surface_gpu_off=0 leaves it
// off from the beginning, and the GPU's firmware hears nothing of it.
static int offSwitch(struct sysctl_oid *,void *,int,struct sysctl_req *req)
{
    const int now=int(__atomic_load_n(&m7::offWished,__ATOMIC_ACQUIRE));
    int wanted=0,err=SYSCTL_OUT(req,&now,sizeof(now));
    if (err || !req->newptr) return err;
    if ((err=SYSCTL_IN(req,&wanted,sizeof(wanted)))) return err;
    if (!m7::OffState::allowed(wanted)) return EINVAL;
    __atomic_store_n(&m7::offHand,1u,__ATOMIC_RELAXED);
    __atomic_store_n(&m7::offWished,unsigned(wanted),__ATOMIC_RELEASE);
    if (!wanted) __atomic_store_n(&m7::offZero,1u,__ATOMIC_RELEASE);
    return 0;
}
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_off,CTLTYPE_INT|CTLFLAG_RW|CTLFLAG_LOCKED,nullptr,0,offSwitch,"I","Surface GPU: off by itself after so many microseconds without work, or 0");
// debug.surface_gpu_off_steady: 1, as at every start, it does not do so while pictures come at every step of the panel and take nearly all of it (GpuTrial.h, offSteady); 0: it does.
static int offSteadySwitch(struct sysctl_oid *,void *,int,struct sysctl_req *req)
{
    const int now=__atomic_load_n(&m7::offSteadyWished,__ATOMIC_RELAXED);
    int wanted=0,err=SYSCTL_OUT(req,&now,sizeof(now));
    if (err || !req->newptr) return err;
    if ((err=SYSCTL_IN(req,&wanted,sizeof(wanted)))) return err;
    if (wanted!=0 && wanted!=1) return EINVAL;
    __atomic_store_n(&m7::offSteadyWished,wanted,__ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_off_steady,CTLTYPE_INT|CTLFLAG_RW|CTLFLAG_LOCKED,nullptr,0,offSteadySwitch,"I","Surface GPU: left on while pictures need nearly all of its time");
// debug.surface_gpu_off_dark: 1, as at every start, the whole GPU with its firmware goes down while the display is dark and nobody has had a job for two seconds (GpuTrial.h, napLook); 0: only GX, as between two pictures.
static int offDarkSwitch(struct sysctl_oid *,void *,int,struct sysctl_req *req)
{
    const int now=__atomic_load_n(&m7::offDarkWished,__ATOMIC_RELAXED);
    int wanted=0,err=SYSCTL_OUT(req,&now,sizeof(now));
    if (err || !req->newptr) return err;
    if ((err=SYSCTL_IN(req,&wanted,sizeof(wanted)))) return err;
    if (wanted!=0 && wanted!=1) return EINVAL;
    __atomic_store_n(&m7::offDarkWished,wanted,__ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_off_dark,CTLTYPE_INT|CTLFLAG_RW|CTLFLAG_LOCKED,nullptr,0,offDarkSwitch,"I","Surface GPU: all of it goes down while the display is dark and nobody needs it");
// debug.surface_gpu_off_nap: 50 to 250, for so many microseconds nobody asks for a GPU that is coming on, and the processor has nothing to do with it (turnip/hardware/0012). 150, as at every
// start since 27.3-1.1.20; 0: a thread asks all the time until it is there.
static int offNapSwitch(struct sysctl_oid *,void *,int,struct sysctl_req *req)
{
    const int now=int(__atomic_load_n(&m7::offNapWished,__ATOMIC_RELAXED));
    int wanted=0,err=SYSCTL_OUT(req,&now,sizeof(now));
    if (err || !req->newptr) return err;
    if ((err=SYSCTL_IN(req,&wanted,sizeof(wanted)))) return err;
    if (!m7::OffState::napAllowed(wanted)) return EINVAL;
    __atomic_store_n(&m7::offNapWished,unsigned(wanted),__ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_off_nap,CTLTYPE_INT|CTLFLAG_RW|CTLFLAG_LOCKED,nullptr,0,offNapSwitch,"I","Surface GPU: so many microseconds nobody asks for it while it is coming on, or 0");

// debug.surface_gpu_offstate, to read only (GpuOff.h, OffState): what has come of it in this start.
static int offState(struct sysctl_oid *,void *,int,struct sysctl_req *req)
{
    // Not on the stack, which other drivers' threads have little left of.
    constexpr size_t room=m7::OffNote::room+800;
    auto *const text=static_cast<char *>(IOMallocData(room));
    if (!text) return ENOMEM;
    int n=m7::OffNote::print(reinterpret_cast<char (&)[m7::OffNote::room]>(*text));
    text[n++]=' ';
    n+=m7::OffNote::printWakes(text+n,room-size_t(n));
    text[n++]=' ';
    n+=m7::OffNote::printStarts(text+n,room-size_t(n));
    const int err=SYSCTL_OUT(req,text,size_t(n)+1);
    IOFreeData(text,room);
    return err;
}
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_offstate,CTLTYPE_STRING|CTLFLAG_RD|CTLFLAG_LOCKED,nullptr,0,offState,"A","Surface GPU: how often and how long it was off");

// debug.surface_gpu_pictures, to read only, since the start (GpuEase.h): how many pictures took how much of a refresh of the GPU, each up to the percentage in SIZES and the last beyond it, at the highest
// clock that is allowed, at a lower one, and both while programs have the GPU work, too; ENDS: how long before the panel's next step they ended, in eighths of a refresh, in the same order. ROW: the one that
// is set; BASE: the one for the pictures, or 0; HOLD: how long the highest stays after a sign of need, in ms; CALLS, LIFTS: how often it was asked for, by pictures and work, and by a program's job after a
// rest; LIFTED: of these the ones that changed it, SEEN and SET how long after the job the driver was at it and had its firmware's answer; RAISED, LOWERED: how often BASE changed; LOWMS: how long pictures had less than the highest; VOTES, VOTE, VOTEMOST: how often the clock was set, and how many microseconds that took.
static int pictures(struct sysctl_oid *,void *,int,struct sysctl_req *req)
{
    using m7::Pictures;using m7::PictureNote;
    constexpr size_t room=1200;
    auto *const text=static_cast<char *>(IOMallocData(room));
    if (!text) return ENOMEM;
    const auto v=[](const uint32_t &n) {return Pictures::read(n);};
    int n=snprintf(text,room,"v=4 wish=%u why=%u row=%u base=%u beat=%u hold=%u calls=%u lifts=%u raised=%u lowered=%u streams=%u lowms=%u votes=%u vote=%u votemost=%u sizes=25,40,55,70,85,100,120,more",
        __atomic_load_n(&m7::easeWish,__ATOMIC_RELAXED),v(PictureNote::why),v(PictureNote::row),v(PictureNote::base),v(PictureNote::beat),v(PictureNote::hold),v(PictureNote::calls),v(PictureNote::lifts),
        v(PictureNote::raised),v(PictureNote::lowered),v(PictureNote::streams),v(PictureNote::low),v(PictureNote::votes),v(PictureNote::vote),v(PictureNote::voteMost));
    static const char *const names[2][Pictures::Kinds]={{" full="," low="," fullshared="," lowshared="},{" endsfull="," endslow="," endsfullshared="," endslowshared="}};
    for (unsigned w=0;w<2;w++) for (unsigned k=0;k<Pictures::Kinds;k++) for (unsigned i=0;i<Pictures::bins;i++)
        n+=snprintf(text+n,room-size_t(n),"%s%u",i ? ",":names[w][k],v((w ? PictureNote::ends:PictureNote::in)[k][i]));
    n+=snprintf(text+n,room-size_t(n)," lifted=%u seen=%u seenmost=%u set=%u setmost=%u",v(PictureNote::lifted),v(PictureNote::seen),v(PictureNote::seenMost),v(PictureNote::set),v(PictureNote::setMost));
    const int err=SYSCTL_OUT(req,text,size_t(n)+1);
    IOFreeData(text,room);
    return err;
}
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_pictures,CTLTYPE_STRING|CTLFLAG_RD|CTLFLAG_LOCKED,nullptr,0,pictures,"A","Surface GPU: how much of a refresh each picture took of it");

// debug.surface_gpu_price: what handing a job to the GPU costs the processor, lock by lock and register by register (turnip/patches/0025). 1 begins to
// count, 0 stops; reading it shows the sums. Off at the start: then each place has one branch more and nothing else.
static int priceSwitch(struct sysctl_oid *,void *,int,struct sysctl_req *req)
{
    constexpr size_t room=3072;
    auto *const text=static_cast<char *>(IOMallocData(room));
    if (!text) return ENOMEM;
    const size_t used=turnip::price(text,room);
    int err=SYSCTL_OUT(req,text,used+1);
    IOFreeData(text,room);
    if (err || !req->newptr) return err;
    // What is read is text, so sysctl(8) writes text, too, and with the zero behind it. 27.3-1.0.15 expected a number here and 27.3-1.0.17 one character:
    // nobody could turn this on with either.
    char word[2]={};
    if (!req->newlen || req->newlen>sizeof(word)) return EINVAL;
    if ((err=SYSCTL_IN(req,word,req->newlen))) return err;
    if ((word[0]!='0' && word[0]!='1') || word[1]) return EINVAL;
    turnip::price(word[0]=='1');
    return 0;
}
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_price,CTLTYPE_STRING|CTLFLAG_RW|CTLFLAG_LOCKED,nullptr,0,priceSwitch,"A","Surface GPU: what a submission costs (1 counts, 0 stops)");

bool SurfaceGPU::start(IOService *provider)
{
    if (!m7::makeBroker() || !IOService::start(provider)) return false;
    sysctl_register_oid(&sysctl__debug_surface_gpu_interrupt);
    sysctl_register_oid(&sysctl__debug_surface_gpu_cache);
    sysctl_register_oid(&sysctl__debug_surface_gpu_prefetch);
    sysctl_register_oid(&sysctl__debug_surface_gpu_far);
    sysctl_register_oid(&sysctl__debug_surface_gpu_price);
    sysctl_register_oid(&sysctl__debug_surface_gpu_most);
    sysctl_register_oid(&sysctl__debug_surface_gpu_ease);
    sysctl_register_oid(&sysctl__debug_surface_gpu_pictures);
    sysctl_register_oid(&sysctl__debug_surface_gpu_off);
    sysctl_register_oid(&sysctl__debug_surface_gpu_off_steady);
    sysctl_register_oid(&sysctl__debug_surface_gpu_off_nap);
    sysctl_register_oid(&sysctl__debug_surface_gpu_off_dark);
    sysctl_register_oid(&sysctl__debug_surface_gpu_offstate);
    // 27.3-1.0.15. Before the worker, which turns the cache on by itself.
    unsigned share=0;
    unsigned rest=0;
    if (PE_parse_boot_argn("surface_gpu_off",&rest,sizeof(rest)) && m7::OffState::allowed(int(rest))) {
        __atomic_store_n(&m7::offWished,rest,__ATOMIC_RELEASE);
        if (!rest || rest<m7::OffState::least) __atomic_store_n(&m7::offHand,1u,__ATOMIC_RELAXED);
    }
    if (PE_parse_boot_argn("surface_gpu_cache",&share,sizeof(share)) && share<=2) __atomic_store_n(&m7::cacheWish,share,__ATOMIC_RELEASE);
    m7::GpuNote::begin();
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
    // 27.3-0.0.16: a program opens the GPU (drivers/gpu/turnip). The accelerator (X1ECpuMetal.cpp), which
    // IOKit asks, passes what it was asked.
    if (name && name->isEqualTo("SurfaceTurnipClient")) {
        if (!task || security || props || client || isInactive()) return kIOReturnBadArgument;
        // 27.3-0.0.20: the driver of the system's own device. WindowServer asks for it once, and a Mac without one has no desktop:
        // whoever comes while the GPU starts waits for it. It took 9.5 s from power-on on the Surface.
        while (!turnip::running() && m7::Broker::read(m7::broker().core)!=2 && surface6::uptimeMs()<60000 && !isInactive())
            IOSleep(5);
        return IOReturn(turnip::client(*static_cast<const turnip::Open *>(task)));
    }
    if (!name || !name->isEqualTo("SurfaceFrames"))
        return IOService::callPlatformFunction(name,wait,task,security,props,client);
    // For the accelerator's client that reads when frames reached the panel (FrameClient.h). Only this in-kernel call gives it out.
    if (!task || !client || security || props || isInactive()) return kIOReturnNotReady;
    *static_cast<m7::Broker **>(client)=&m7::broker();
    return kIOReturnSuccess;
}

void SurfaceGPU::worker(void *arg,wait_result_t)
{
    auto *self=static_cast<SurfaceGPU *>(arg);
    auto *gpu=IONewZero(m7::Device,1);
    if (gpu) {
        unsigned board=0;
        gpu->display=PE_parse_boot_argn("m6-board",&board,sizeof(board)) && M6Has(board,M6_DISPLAY);
        gpu->broker=&m7::broker();
        gpu->began=self->began;
        gpu->owner=self;
        gpu->start();
    }
    // Whoever waits for the GPU (callPlatformFunction above) learns that it does not come, or has gone.
    m7::Broker::store(m7::broker().core,2);
    if (gpu) {
        gpu->finish();
        IODelete(gpu,m7::Device,1);
    }
    self->release();
    thread_terminate(current_thread());
}
