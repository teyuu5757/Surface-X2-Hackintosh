/* SPDX-License-Identifier: MIT */
/* The Surface's start for TurnipMetal's kernel core: see SurfaceTurnip.h. The order is upstream's (onepluspad-2pro-macos,
 * adreno830/Adreno830Start.cpp: stageBuffers, cpStartOnce, finishSecure, stageMetal) and Linux's (a8xx_hw_init); each register value is
 * the one the Surface's own driver has used on the device, and where there is none, the one Linux has for chip 0x44060000. */
#include "A830Clock.h"
#include "A830Rings.h"
#include "GpuDevice.h"
#include "NativeAdrenoGpuContext.h"
#include "NativeAdrenoPwrup.h"
#ifndef GPU_HOST_TEST
#include "GpuUserClient.h"
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOMemoryDescriptor.h>
#else
#include <IOKit/IOBufferMemoryDescriptor.h>
#endif
#include "Doze.h"
#include "SurfaceTurnip.h"
#include "X285Lists.h"

namespace {
/* The SMMU's registers, in bytes (ARM IHI 0062, as drivers/gpu/GpuMemory.h has them). */
enum : uint32_t {Smr=0x800,S2cr=0xc00,Cbar=0x1000,Cba2r=0x1800,BankBytes=0x1000,SmmuBytes=0x40000};
enum : uint32_t {Sctlr=0,Tcr2=0x10,Ttbr0=0x20,Ttbr1=0x28,Tcr=0x30,Mair0=0x38,Mair1=0x3c,Fsr=0x58,TlbiAll=0x618,TlbStatus=0x7f4};
enum : uint32_t {StreamFaults=0x20000,RouteMask=0x300ff,TlbBudget=262144};
/* TCR2.AS, 16 bits of ASID, and SCTLR.CFIE, an interrupt for a fault: the Surface's bank has had neither (GpuMemory.h, bind). */
enum : uint32_t {WideAsid=1u<<4,FaultInterrupt=1u<<6,CoherentWalk=1u<<14};

struct DozeIo {
    static constexpr uint32_t patience=1000;
#ifdef GPU_HOST_TEST
    static constexpr uint32_t belt=1000000;             /* so that a call that gets lost is seen */
#else
    static constexpr uint32_t belt=100;
#endif
    static void between() {}
    static bool stopped();
    static bool busy();
    static void pause();
    static void arm(const void *event,uint32_t ms) {GpuAssertWait(const_cast<void *>(event),GpuDeadlineAfterNs(uint64_t(ms)*1000000),false);}
    static void sleep() {GpuBlock();}
    static void disarm() {GpuClearWait();}
    static void wake(void *event) {GpuWakeup(event);}
};
struct Turnip {
    turnip::Setup setup{};
    NativeAdrenoGpuContext context;
    NativeAdrenoGpuBuffer buffers[GpuBufferCount]{};
    A830Rings rings;
    GpuDevice device;
    ArmSmmu4KIo io{};
    NativeAdrenoSmmuProgrammer programmer{};
    GpuMemory canvas;                                   /* for the checks, at an address like a program's */
    GpuRange canvasAt;
    /* The display's: two pictures, a page of commands, and the kernel's own connection that has them. */
    struct {
        GpuMemory pictures,words,page;
        GpuRange at,wordsAt;
        GpuConnection *client=nullptr;
        GpuQueueCreated queue{};
        uint64_t value=0;                               /* of the last copy */
        uint32_t width=0,height=0,row=0,turn=0;
    } show;
    uint64_t ticked=0;
    GpuRange hollow;                                    /* one page without memory, for the first of its kind to be at the start */
    bool rung=false,core=false,running=false,stopped=false,failed=false;     /* rung: the rings are attached */
    bool loses=false;                                   /* the SMMU drops what is written where there is no memory */
    uint32_t closed=0,inside=0;
    /* The interrupt (SurfaceTurnip.h, heed). seen: since when an end has been told and not noticed; known: the rings' numbers when an end was
     * noticed last. The rest is the service thread's: the numbers and the handler's count at its last look, whether an end was without its
     * interrupt then, and how many of the lost ones are long ago. */
    struct {
        GpuCall *retire=nullptr;
        turnip::Heard heard{};
        uint32_t how=0,fault=0,idle=0,known=0;
        uint64_t seen=0;
        uint32_t numbers=0,ends=0,from=0,past=0;
        uint32_t inside=0,barred=0,before=0;            /* handlers under way; none is to touch the GPU; how it was before halt() */
        bool listens=false,alone=false;
    } line;
    /* Whether the CP gets on while there is work (stands): what it was at when somebody looked last. */
    struct {
        uint64_t at=0,moved=0,commands=0;
        uint32_t ended=0,read=0,left=0;
        bool armed=false;
    } pace;
    /* A program's job after a rest (handed): when the last one came, whether the service thread has not taken note yet, how often. */
    struct {uint64_t last=0,from=0;uint32_t count=0;} lift;
    /* Writes that the GMU has dropped because the GPU was off (fenceStatus): since when this one is given again, and what has come of them. */
    struct {uint64_t from=0;uint32_t rested=0,left=0,lit=0;bool called=false;turnip::Wakes all{};} wake;
    uint64_t ended=0;                                   /* when a job's end was noticed the last time */
    /* Who holds the GPU, and its sleep for a dark display (../GpuTrial.h, napLook). */
    Doze<DozeIo> nap;
    turnip::Hang hang=turnip::NoHang;
    bool halted=false;                                  /* between halt() and revive(): the GPU's registers are not there */
};
Turnip *g;
#ifdef GPU_HOST_TEST
}
namespace turnip {uint64_t lateBy;}              /* by how much the test has the service thread's clock ahead */
namespace {
using turnip::lateBy;
#else
constexpr uint64_t lateBy=0;
#endif

/* After stop() nothing here touches the GPU or its SMMU again, nor calls the Surface's driver: that takes the GPU's power next, and may
 * be gone later. stop() waits for whoever is inside. The programs' threads come here through the rings, the walker and the core's log,
 * at any time. */
struct Inside {
    bool open;
    Inside()
    {
        __atomic_add_fetch(&g->inside,1u,__ATOMIC_SEQ_CST);
        open=!__atomic_load_n(&g->closed,__ATOMIC_SEQ_CST);
        if(!open)__atomic_sub_fetch(&g->inside,1u,__ATOMIC_SEQ_CST);
    }
    ~Inside() {if(open)__atomic_sub_fetch(&g->inside,1u,__ATOMIC_SEQ_CST);}
};

uint32_t rd(uint32_t reg) {return g->setup.bus.rd(g->setup.bus.cookie,reg);}
void wr(uint32_t reg,uint32_t value) {g->setup.bus.wr(g->setup.bus.cookie,reg,value);}
/* Keeps the GPU on for a thread of the Surface's driver, as long as it lasts. NOT OK: it did not come on, and nothing of it may be touched. */
struct Awake {
    const bool ok;
    Awake():ok(!g->setup.bus.hold || g->setup.bus.hold(g->setup.bus.cookie)) {}
    ~Awake() {if(ok && g->setup.bus.let)g->setup.bus.let(g->setup.bus.cookie);}
};
uint32_t mmu(uint32_t at) {return g->setup.bus.mmu(g->setup.bus.cookie,at);}
void mmuPut(uint32_t at,uint32_t value) {g->setup.bus.mmuPut(g->setup.bus.cookie,at,value);}
void delay(uint32_t us) {g->setup.bus.delay(g->setup.bus.cookie,us);}
void barrier()
{
#if defined(__aarch64__)
    __asm__ volatile("dsb sy" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}
uint32_t bankAt(unsigned bank) {return g->setup.contexts+bank*BankBytes;}

/* ---- The SMMU context: what NativeAdrenoSmmuContext asks of a board ------------------------------------------------------ */
/* The Surface's driver has surveyed the SMMU, enabled this bank on its own tables and routed streams 0 and 1 to it (Domain::bind);
 * the GMU's bank and stream stay as they are. Nothing of the GPU's runs yet, so the bank is turned to the core's tables in place. */
bool routed(unsigned bank,const ArmSmmu4KStream &s)
{
    return s.slot<128 && mmu(Smr+4*s.slot)==(0x80000000u|s.sid) && (mmu(S2cr+4*s.slot)&RouteMask)==bank;
}
IOReturn claim(void *,unsigned bank,const ArmSmmu4KStream *stream)
{
    return stream && bank==g->setup.bank && routed(bank,*stream)?kIOReturnSuccess:kIOReturnNotReady;
}
IOReturn program(void *,unsigned bank,const ArmSmmu4KContextImage *image,uint64_t ttbr1,NativeAdrenoSmmuProgramReport *report)
{
    *report={};
    if(!image || bank!=g->setup.bank || image->ttbr0>>48!=g->setup.asid || (ttbr1 && ttbr1>>48!=g->setup.asid))return kIOReturnBadArgument;
    /* The core writes its tables through the CPU's caches and cleans nothing, so the SMMU has to read them there: the walk is
     * cacheable (TCR 0x3500, as Linux has it where the SMMU says it can). The Surface's driver cleaned its tables and had 0x2000. */
    if(!(g->setup.id0&CoherentWalk))return kIOReturnUnsupported;
    const uint32_t at=bankAt(bank);
    ArmSmmu4KContextImage want=*image;
    want.ttbr1=ttbr1;
    want.tcr2&=~uint32_t(WideAsid);
    want.sctlr&=~uint32_t(FaultInterrupt);
    report->want=want;report->context_offset=at;
    uint32_t writes=0;
    const auto put=[&](uint32_t reg,uint32_t value) {mmuPut(reg,value);++writes;};
    /* The order of Domain::bind. */
    report->step=1;
    put(at+Sctlr,0);
    if(mmu(at+Sctlr)&1)return kIOReturnIOError;
    put(Cbar+4*bank,want.cbar);put(Cba2r+4*bank,want.cba2r);
    put(at+Tcr2,want.tcr2);put(at+Tcr,want.tcr);
    put(at+Ttbr0,uint32_t(want.ttbr0));put(at+Ttbr0+4,uint32_t(want.ttbr0>>32));
    put(at+Ttbr1,uint32_t(want.ttbr1));put(at+Ttbr1+4,uint32_t(want.ttbr1>>32));
    put(at+Mair0,want.mair0);put(at+Mair1,want.mair1);
    report->step=2;
    if(ArmSmmu4KSyncContextTlb(&g->io,at,g->setup.asid,TlbBudget)!=ArmSmmu4KSuccess)return kIOReturnTimeout;
    report->step=3;
    put(at+Sctlr,want.sctlr);
    barrier();
    ArmSmmu4KContextImage &got=report->got;
    got.sctlr=mmu(at+Sctlr);got.cbar=mmu(Cbar+4*bank);got.cba2r=mmu(Cba2r+4*bank);got.tcr=mmu(at+Tcr);got.tcr2=mmu(at+Tcr2);
    got.mair0=mmu(at+Mair0);got.mair1=mmu(at+Mair1);
    got.ttbr0=mmu(at+Ttbr0)|uint64_t(mmu(at+Ttbr0+4))<<32;got.ttbr1=mmu(at+Ttbr1)|uint64_t(mmu(at+Ttbr1+4))<<32;
    report->fsr=mmu(at+Fsr);report->writes=writes;
    report->mismatch=uint32_t((got.cbar&0x30000)!=0x10000)|uint32_t(!(got.cba2r&1))<<1|uint32_t(got.tcr!=want.tcr)<<2|
        uint32_t(got.tcr2!=want.tcr2)<<3|uint32_t(got.mair0!=want.mair0)<<4|uint32_t(got.mair1!=want.mair1)<<5|
        uint32_t(got.ttbr0!=want.ttbr0)<<6|uint32_t(got.ttbr1!=want.ttbr1)<<7|uint32_t(!(got.sctlr&1))<<8;
    /* What Domain::bind requires of a bank it enabled, and the walk the core depends on. TCR2 and MAIR are recorded only. */
    if(report->mismatch&0x1c7)return kIOReturnIOError;
    report->step=4;
    return kIOReturnSuccess;
}
IOReturn route(void *cookie,unsigned bank,const ArmSmmu4KStream *stream) {return claim(cookie,bank,stream);}
IOReturn verify(void *,unsigned bank,const ArmSmmu4KStream *streams,size_t count)
{
    if(!streams || !count || bank!=g->setup.bank)return kIOReturnBadArgument;
    for(size_t i=0;i<count;++i)if(!routed(bank,streams[i]))return kIOReturnNotReady;
    return mmu(bankAt(bank)+Sctlr)&1?kIOReturnSuccess:kIOReturnNotReady;
}
/* Nobody gets through any more: the streams fault, and stay matched. */
IOReturn fault(void *,unsigned bank,const ArmSmmu4KStream *streams,size_t count)
{
    if(!streams || bank!=g->setup.bank)return kIOReturnBadArgument;
    IOReturn status=kIOReturnSuccess;
    for(size_t i=0;i<count;++i) {
        if(streams[i].slot>127 || mmu(Smr+4*streams[i].slot)!=(0x80000000u|streams[i].sid)) {status=kIOReturnNotReady;continue;}
        mmuPut(S2cr+4*streams[i].slot,StreamFaults);
        if((mmu(S2cr+4*streams[i].slot)&0x30000)!=StreamFaults)status=kIOReturnIOError;
    }
    return status;
}
IOReturn disable(void *,unsigned bank)
{
    if(bank!=g->setup.bank)return kIOReturnBadArgument;
    const uint32_t at=bankAt(bank);
    mmuPut(at+Sctlr,0);
    mmuPut(at+TlbiAll,0);
    return mmu(at+Sctlr)&1 || ArmSmmu4KSyncContextTlb(&g->io,at,g->setup.asid,TlbBudget)!=ArmSmmu4KSuccess?kIOReturnIOError:kIOReturnSuccess;
}
/* What the GPU writes to this page is lost and faults nowhere: Linux's qcom_adreno_smmu_set_prr_addr() and _bit(), which it has for the
 * X2's SMMU too (glymur.dtsi: "qcom,adreno-smmu", "qcom,smmu-500"); upstream's A830Smmu::discardPage(). */
enum : uint32_t {PrrLow=0x6008,PrrHigh=0x600c,Actlr=4,ActlrPrr=1u<<5};
IOReturn discard(void *,unsigned bank,uint64_t physical)
{
    if(bank!=g->setup.bank)return kIOReturnBadArgument;
    const uint32_t at=bankAt(bank)+Actlr;
    mmuPut(PrrLow,uint32_t(physical));mmuPut(PrrHigh,uint32_t(physical>>32));
    barrier();
    mmuPut(at,mmu(at)|ActlrPrr);
    barrier();
    g->loses=mmu(at)&ActlrPrr;
    return g->loses?kIOReturnSuccess:kIOReturnUnsupported;
}

int smmuRead(void *,size_t at,uint32_t *value)
{
    const Inside in;
    if(!in.open || at>SmmuBytes-4)return 1;
    *value=mmu(uint32_t(at));
    /* The kit asks again at once, 262144 times; the Surface's driver has given a context a microsecond between questions and a fifth
     * of a second in all, for the accesses the GPU has begun (Linux's arm-smmu: a second). */
    if((at&(BankBytes-1))==TlbStatus && *value&1)delay(1);
    return 0;
}
int smmuWrite(void *,size_t at,uint32_t value)
{
    const Inside in;
    if(!in.open || at>SmmuBytes-4)return 1;
    mmuPut(uint32_t(at),value);
    return 0;
}
int smmuWide(void *,size_t at,uint64_t value)
{
    const Inside in;
    if(!in.open || at>SmmuBytes-8 || at&7)return 1;
    g->setup.bus.mmuWide(g->setup.bus.cookie,uint32_t(at),value);
    return 0;
}
int ioBarrier(void *) {barrier();return 0;}

/* ---- The rings' registers ------------------------------------------------------------------------------------------------ */
int ringWrite(void *,uint32_t reg,uint32_t value)
{
    const Inside in;
    if(!in.open)return 1;
    wr(reg,value);
    return 0;
}
int ringRead(void *,uint32_t reg,uint32_t *value)
{
    const Inside in;
    *value=in.open?rd(reg):~0u;
    return !in.open;
}
int fenceStatus(void *,int clear,uint32_t *status)
{
    const Inside in;
    *status=0;
    if(!in.open)return 1;
    *status=rd(A8XX_GMUAO_AHB_FENCE_STATUS);
    /* Under the rings' lock, as every write of a pointer. */
    auto &w=g->wake;
    if(*status) {
        if(!w.from) {
            const uint64_t ended=__atomic_load_n(&g->ended,__ATOMIC_RELAXED);
            w.from=GpuNow();                            /* the clock has been running for a while */
            w.rested=ended && w.from>ended?uint32_t(GpuAbsToNs(w.from-ended)/1000):0;
            w.called=false;w.left=w.lit=0;
        } else if(!w.called && GpuNow()-w.from>=GpuNsToAbs(turnip::SlowWakeNs)) {
            /* By itself it takes long. The service's thread can have the GMU put it on, and waits for that (round). */
            w.called=true;
            g->nap.call();
        }
        /* How far it is: both are the GMU's own, which is always there, and read as GpuTrial.h's revival does. */
        const uint32_t at=uint32_t(GpuAbsToNs(GpuNow()-w.from)/1000)|1;
        if(!w.left && (rd(A8XX_GMUCX_RPMH_POWER_STATE)&0xf)!=A830_GMU_RPMH_POWER_STATE_IFPC)w.left=at;
        if(!w.lit && !(rd(A8XX_GMUCX_GFX_PWR_CLK_STATUS)&3))w.lit=at;
    }
    else if(w.from) {
        const uint32_t us=uint32_t(GpuAbsToNs(GpuNow()-w.from)/1000);
        w.from=0;
        ++w.all.count;w.all.sum+=us;if(w.all.most<us)w.all.most=us;
        if(g->setup.bus.woke)g->setup.bus.woke(g->setup.bus.cookie,us,w.rested,w.left?w.left:us,w.lit?w.lit:us);
    }
    if(clear && *status)wr(A8XX_GMUAO_AHB_FENCE_STATUS_CLR,A830_AHB_FENCE_STATUS_CLR_VALUE);
    return 0;
}
void ringDelay(void *,uint32_t us)
{
    const Inside in;
    if(in.open)delay(us);
}

/* ---- What the core asks about power: the Surface's GPU is awake, but for a dark display with nothing to do (doze) ------------ */
bool DozeIo::stopped() {return __atomic_load_n(&g->stopped,__ATOMIC_SEQ_CST);}
bool DozeIo::busy() {return turnip::pending();}
void DozeIo::pause() {delay(1);}
/* On a program's thread, or the one that awake() has the work handed to. The service's own never comes here while the GPU sleeps. */
IOReturn acquire(void *) {return g->nap.acquire()?kIOReturnSuccess:kIOReturnNotResponding;}
void release(void *) {g->nap.release();}
bool awake(void *) {return g->nap.awake();}
void placed(void *) {}
/* Whoever waits looks by itself, unless the interrupt is relied on. */
bool polled(void *) {return __atomic_load_n(&g->line.how,__ATOMIC_ACQUIRE)!=turnip::Rely;}
void ringFailed(void *) {g->failed=true;}
void logLine(const char *line)
{
    if(!g || !g->setup.bus.log)return;
    const Inside in;
    if(in.open)g->setup.bus.log(g->setup.bus.cookie,line);
}
bool smmuBegin(void *) {return !g->stopped;}
void smmuEnd(void *) {}
bool smmuStill(void *) {return g->stopped;}

/* A descriptor of memory that is no task's and not the kernel's: what the loader set aside for the display. */
#ifdef GPU_HOST_TEST
}
IOMemoryDescriptor *hostPhysical(uint64_t physical,uint64_t bytes);
extern GpuServices hostServices;
namespace {
IOMemoryDescriptor *hostOrPhysical(uint64_t physical,uint64_t bytes) {return hostPhysical(physical,bytes);}
#else
IOMemoryDescriptor *hostOrPhysical(uint64_t physical,uint64_t bytes)
{
    return IOMemoryDescriptor::withPhysicalAddress(physical,bytes,kIODirectionInOut);
}
#endif

/* ---- The interrupt -------------------------------------------------------------------------------------------------------- */
enum : uint32_t {LineBits=A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS|A8XX_RBBM_INT_0_CP_SW};    /* a job's end, a switch's */
enum : uint32_t {LineIdle=64,LineLost=8,LineRound=4096};   /* so many calls in a row that got nothing out of the way; so many ends without a call, among so many */
void add(uint32_t &counter,uint32_t n=1) {__atomic_add_fetch(&counter,n,__ATOMIC_RELAXED);}
/* The GPU raises it no more. */
void hush() {wr(A8XX_RBBM_INT_0_MASK,0);barrier();(void)rd(A8XX_RBBM_INT_0_MASK);}
/* For good: at the interrupt controller first, for that works whatever the GPU is at. TOUCH: its own registers may be touched now. */
void giveUp(uint32_t fault,bool touch=true)
{
    auto &l=g->line;
    uint32_t none=0;
    __atomic_compare_exchange_n(&l.fault,&none,fault,false,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED);
    __atomic_store_n(&l.how,uint32_t(turnip::HeedNot),__ATOMIC_RELEASE);
    if(g->setup.bus.silence)g->setup.bus.silence(g->setup.bus.cookie);
    if(touch)hush();
}
/* The number of the newest job that has ended, of all rings together: it only tells whether there is a new one. */
uint32_t numbers()
{
    uint32_t all=0;
    for(unsigned ring=0;ring<GpuRings::Count;++ring)all+=g->rings.completed(ring);
    return all;
}
/* An end was noticed, by whomever (patches/0010). */
void noticed()
{
    auto &l=g->line;
    __atomic_store_n(&g->ended,GpuNow(),__ATOMIC_RELAXED);
    __atomic_store_n(&l.known,numbers(),__ATOMIC_SEQ_CST);
    const uint64_t told=__atomic_exchange_n(&l.seen,uint64_t(0),__ATOMIC_ACQ_REL);
    if(!told)return;
    const uint64_t now=GpuNow();
    const uint32_t us=now>told?uint32_t(GpuAbsToNs(now-told)/1000):0;
    turnip::Late &late=l.heard.late[__atomic_load_n(&l.how,__ATOMIC_RELAXED)==turnip::Rely];
    uint32_t in=0;
    while(in<sizeof late.steps/sizeof late.steps[0] && us>=late.steps[in])++in;
    add(late.count);add(late.sum,us);add(late.in[in]);
    for(uint32_t most=__atomic_load_n(&late.most,__ATOMIC_RELAXED);us>most &&
        !__atomic_compare_exchange_n(&late.most,&most,us,true,__ATOMIC_RELAXED,__ATOMIC_RELAXED);) {}
}
/* A program's job is on its ring (patches/0022), the first that this program has for RESTED. On the program's thread and under the core's lock: short, and it takes none.
 * Until 27.3-1.1.12 the rest was that of all programs together. Beside a film, which hands in jobs all the time, nobody's first job ever came after one (measured: half a millisecond took 1.5 to 2.0). */
void handed(uint64_t rested)
{
    const uint64_t now=GpuNow();
    __atomic_store_n(&g->lift.last,now,__ATOMIC_RELEASE);
    if(rested<GpuNsToAbs(turnip::RestNs))return;
    __atomic_store_n(&g->lift.from,now,__ATOMIC_RELEASE);
    add(g->lift.count);
    g->nap.call();
}
/* The handler, on whichever CPU has it, with interrupts off. As A830Irq::primary of upstream (onepluspad-2pro-macos, adreno830/A830Irq.cpp): read,
 * clear what was read, then act; what needs a thread goes to one. Only the two bits that are let through are ever cleared. */
void raised(void *)
{
    auto &l=g->line;
    add(l.heard.calls);
    /* halt() waits until nobody is in here any more, and then takes the GPU's power. */
    struct Under {
        uint32_t &n;
        explicit Under(uint32_t &of):n(of) {__atomic_add_fetch(&n,1u,__ATOMIC_SEQ_CST);}
        ~Under() {__atomic_sub_fetch(&n,1u,__ATOMIC_SEQ_CST);}
    } const under(l.inside);
    if(__atomic_load_n(&l.barred,__ATOMIC_SEQ_CST))return;
    const Inside in;
    if(!in.open)return;                                 /* stop() came while this was on its way, and has silenced the line */
    gpuPrice.interrupt();
    const GpuTimed all(GpuPrice::Handler);
    /* What raised it was on a moment ago. If it has gone off since, nothing of it is touched: the ends are in memory, and a line that stays up counts as one with no reason. */
    const struct Alive {
        const uint32_t how;
        Alive():how(g->setup.bus.alive?g->setup.bus.alive(g->setup.bus.cookie):1) {}
        ~Alive() {if(how==2)g->setup.bus.done(g->setup.bus.cookie);}
    } alive;
    if(!alive.how) {
        add(l.heard.empty);
        if(++l.idle>=LineIdle) {giveUp(turnip::Storm,false);return;}
        if(__atomic_load_n(&l.how,__ATOMIC_ACQUIRE)!=turnip::Rely)return;
        g->device.completed();
        GpuCallEnter(l.retire);
        return;
    }
    const auto reads=[] {const GpuTimed time(GpuPrice::HandlerReads);return rd(A8XX_RBBM_INT_0_STATUS);};
    const uint32_t why=reads()&LineBits;
    if(why) {const GpuTimed time(GpuPrice::HandlerClears);wr(A8XX_RBBM_INT_CLEAR_CMD,why);barrier();}
    /* The line is a level: with no reason, or one that stays although it was cleared, it is raised again at once, and this CPU would do nothing
     * else any more. So what counts is whether a bit went, as in upstream's A830IrqGuard::note. A new end may have set it again meanwhile: that is
     * not so many times in a row. */
    if(why && (reads()&why)!=why)l.idle=0;
    else {
        add(l.heard.empty);
        if(++l.idle>=LineIdle) {giveUp(turnip::Storm);return;}
        if(!why)return;
    }
    if(why&A8XX_RBBM_INT_0_CP_SW)add(l.heard.moves);
    if(why&A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS) {
        /* Whoever looked at the same moment may have been first: then there is nothing left to be noticed. */
        const auto open=[&] {return numbers()!=__atomic_load_n(&l.known,__ATOMIC_SEQ_CST);};
        uint64_t none=0;
        if(open()) {
            __atomic_compare_exchange_n(&l.seen,&none,GpuNow()|1,false,__ATOMIC_SEQ_CST,__ATOMIC_RELAXED);
            if(!open())__atomic_store_n(&l.seen,uint64_t(0),__ATOMIC_SEQ_CST);
        }
        add(l.heard.ends);
    }
    if(__atomic_load_n(&l.how,__ATOMIC_ACQUIRE)!=turnip::Rely)return;
    /* completed() also ends a switch and has the rings go on. */
    g->device.completed();
    GpuCallEnter(l.retire);
}
/* From the service thread's look, before it notices anything itself: whether the ends since the last one came with an interrupt. One that is on
 * its way has come by the next look. */
void lineWatched()
{
    auto &l=g->line;
    if(__atomic_load_n(&l.how,__ATOMIC_RELAXED)==turnip::HeedNot)return;
    /* In this order: an end that comes in between is then in the numbers alone, and its interrupt in the next look's count. */
    const uint32_t ends=__atomic_load_n(&l.heard.ends,__ATOMIC_ACQUIRE),now=numbers();
    if(ends-l.from>=LineRound) {l.from=ends;l.past=l.heard.lost;}
    if(ends==l.ends && l.alone) {
        add(l.heard.lost);
        l.alone=false;
        if(l.heard.lost-l.past>=LineLost) {const Awake awake;giveUp(turnip::LostSome,awake.ok);return;}
    } else l.alone=ends==l.ends && now!=l.numbers;
    l.numbers=now;l.ends=ends;
}

uint32_t fail(turnip::Report &report,IOReturn status,uint32_t detail=0,uint32_t value=0)
{
    report.status=uint32_t(status?status:kIOReturnIOError);report.detail=detail;report.value=value;
    return report.status;
}
/* As the Surface's driver waits for its one ring (GpuTrial.h, submit and idle): the CP has read all there is, and is idle but for the
 * register interface itself. */
IOReturn settled(uint32_t wptr,uint32_t *seen)
{
    for(uint32_t i=0;i<200000;++i) {
        if(!(i&31) && !g->setup.bus.healthy(g->setup.bus.cookie)) {*seen=~0u;return kIOReturnNotResponding;}
        *seen=rd(A8XX_CP_RB_RPTR);
        if(*seen==wptr && !(rd(A8XX_RBBM_STATUS)&~1u))return kIOReturnSuccess;
        delay(10);
    }
    return kIOReturnTimeout;
}
/* A register of one pipe, the first slice: a8xx_read_pipe_slice. */
uint32_t pipeRead(uint32_t pipe,uint32_t reg)
{
    wr(A8XX_CP_APERTURE_CNTL_HOST,A8XX_CP_APERTURE_CNTL_HOST_PIPE(pipe));
    const uint32_t value=rd(reg);
    wr(A8XX_CP_APERTURE_CNTL_HOST,0);
    return value;
}
void pipeWrite(uint32_t pipe,uint32_t reg,uint32_t value)
{
    wr(A8XX_CP_APERTURE_CNTL_HOST,A8XX_CP_APERTURE_CNTL_HOST_PIPE(pipe));
    wr(reg,value);
    wr(A8XX_CP_APERTURE_CNTL_HOST,0);
}
/* "Enable the GMEM save/restore feature for preemption" (a8xx_hw_init), BR's. */
enum : uint32_t {GmemSaveRestore=0x8e50};

/* What the registers of the lists hold. */
struct Listed {
    enum : uint32_t {Ifpc=sizeof turnip::x285Ifpc/4,Pwrup=sizeof turnip::x285Pwrup/4,Dynamic=turnip::x285Triplets};
    uint32_t ifpc[Ifpc],pwrup[Pwrup],dynamic[Dynamic];
    /* EACH(pipe, register, where it is kept), the lists in their order; the third pipe by pipe. */
    template<class F> void each(F f)
    {
        for(uint32_t i=0;i<Ifpc;++i)f(0,turnip::x285Ifpc[i],ifpc[i]);
        for(uint32_t i=0;i<Pwrup;++i)f(0,turnip::x285Pwrup[i],pwrup[i]);
        uint32_t n=0;
        for(uint32_t pipe=turnip::FirstPipe;pipe<=turnip::LastPipe;++pipe)
            for(const turnip::PipeReg &r:turnip::x285Dynamic)if(r.pipes>>pipe&1)f(pipe,r.reg,dynamic[n++]);
    }
};
Listed listed;
/* a8xx_patch_pwrup_reglist. EARLY: the CP has not started, and the GPU is in the mode it comes up in. The GMEM's two limits are written
 * only out of it, so they are not read either: GC's is what Bus::normal will write, and nobody writes LPAC's. */
enum : uint32_t {GcGmemProtect=0x8e09,LpacGmemProtect=0x8e0a,Unreadable=0xdeafbead};
void keepList(turnip::Report &report,bool early)
{
    listed.each([&](uint32_t pipe,uint32_t reg,uint32_t &kept) {
        uint32_t now;
        if(early && (reg==GcGmemProtect || reg==LpacGmemProtect))now=reg==GcGmemProtect?(g->setup.gmemBytes>>12)<<16:0;
        else now=pipe?pipeRead(pipe,reg):rd(reg);
        if(early)report.blind+=now==Unreadable;
        else report.differs+=now!=kept && reg!=GmemSaveRestore;
        kept=now;
    });
}
IOReturn writeList(turnip::Report &report,bool empty)
{
    /* One register does not read as it was written (0x20006, 6 on the Surface in every start since rc9): the list gets what was
     * written, or a switch of rings would change it. The GMEM's save and restore is on, whatever a check has it at now. */
    static uint32_t ifpc[Listed::Ifpc],pwrup[Listed::Pwrup],dynamic[Listed::Dynamic*3];
    uint32_t pairs=0,triplets=0;
    listed.each([&](uint32_t pipe,uint32_t reg,uint32_t &kept) {
        const uint32_t value=reg==A8XX_RB_CMP_NC_MODE_CNTL?g->setup.compressor:reg==GmemSaveRestore?1:kept;
        if(!pipe) {
            if(pairs<Listed::Ifpc)ifpc[pairs]=value;else pwrup[pairs-Listed::Ifpc]=value;
            ++pairs;
            return;
        }
        dynamic[triplets*3]=A8XX_CP_APERTURE_CNTL_HOST_PIPE(pipe);dynamic[triplets*3+1]=reg;dynamic[triplets*3+2]=value;
        ++triplets;
    });
    const uint32_t all=empty?0:1;
    const A830PwrupTables tables={turnip::x285Ifpc,ifpc,Listed::Ifpc*all,turnip::x285Pwrup,pwrup,Listed::Pwrup*all,dynamic,triplets*all};
    size_t written=0;
    const NativeAdrenoGpuBuffer &page=g->buffers[GpuBufferPwrup];
    const IOReturn status=NativeAdrenoPwrup::buildGen8(tables,const_cast<void *>(page.cpu),size_t(page.bytes),&written);
    barrier();
    report.listBytes=uint32_t(written);report.pairs=pairs*all;report.triplets=triplets*all;
    return status;
}
/* Registers of the lists that read something else now get back what they had. */
void repairList(turnip::Report &report)
{
    listed.each([&](uint32_t pipe,uint32_t reg,uint32_t &kept) {
        const uint32_t now=pipe?pipeRead(pipe,reg):rd(reg),want=reg==GmemSaveRestore?1:kept;
        if(now==want)return;
        if(report.lost<sizeof report.losses/sizeof report.losses[0])report.losses[report.lost]={pipe<<16|reg,want,now};
        ++report.lost;
        const uint32_t put=reg==A8XX_RB_CMP_NC_MODE_CNTL?g->setup.compressor:want;
        if(pipe)pipeWrite(pipe,reg,put);else wr(reg,put);
    });
    barrier();
}

/* A submission of ring ON has ended. */
IOReturn fenced(unsigned on,uint32_t number)
{
    for(uint32_t i=0;i<200000;++i) {
        if(!(i&31) && !g->setup.bus.healthy(g->setup.bus.cookie))return kIOReturnNotResponding;
        g->rings.look();
        if(g->rings.failed())return kIOReturnIOError;
        if(int32_t(g->rings.completed(on)-number)>=0 && g->rings.current()==on)return kIOReturnSuccess;
        delay(10);
    }
    return kIOReturnTimeout;
}
/* One check (RingChecks.h). A result that is wrong ends nothing; a CP that does not answer does. */
IOReturn check(turnip::Report &report,uint32_t which,unsigned on)
{
    static uint32_t words[turnip::CheckWords];
    turnip::Check &c=report.checks[report.checked];
    c={};c.which=which;
    report.step=turnip::Checks;
    g->setup.bus.step(g->setup.bus.cookie,turnip::Checks,which);
    auto *const page=static_cast<volatile uint32_t *>(g->canvas.mapping());
    auto *const low=static_cast<volatile uint32_t *>(const_cast<void *>(g->buffers[GpuBufferScratch].cpu));
    turnip::checkPaint(page);turnip::checkPaint(low);
    barrier();
    const uint32_t count=turnip::checkWords(words,turnip::CheckWords,g->canvasAt.iova,GpuScratchIova,g->setup.caches);
    NativeAdrenoRing &ring=g->rings[on];
    uint32_t number=0,seen=0;
    IOReturn status=count>turnip::CheckWords?kIOReturnNoResources:kIOReturnSuccess;
    if(!status && which<turnip::CheckBegun) {
        /* No switch is set up, and nothing yields. */
        if(!(status=ring.submitRaw(words,count,&number)))status=settled(number,&seen);
    } else if(!status) {
        status=which==turnip::CheckFramed || which==turnip::CheckAlone?ring.submitFramed(words,count,&number):ring.submit(words,count,&number);
        if(!status)status=ring.rest();
        if(!status)status=fenced(on,number);
        if(!status)status=settled(ring.writeIndex(),&seen);
    }
    barrier();
    if(!(c.status=uint32_t(status)))turnip::checkJudge(page,low,c);
    ++report.checked;
    return status;
}
/* Whether a switch of rings harms what the GPU draws. If it does, the CP stays on ring 0, whose registers the CPU puts back. */
IOReturn checksBegun(turnip::Report &report)
{
    enum : unsigned {Desktop=A830Rings::Desktop};
    const auto good=[&](uint32_t which) {
        for(uint32_t i=0;i<report.checked;++i)if(report.checks[i].which==which)return report.checks[i].good();
        return false;
    };
    IOReturn status;
    if((status=check(report,turnip::CheckBegun,Desktop)) || (status=check(report,turnip::CheckOther,1)) ||
       (status=check(report,turnip::CheckFramed,1)) || (status=check(report,turnip::CheckBack,Desktop)))return status;
    const auto *const list=static_cast<const volatile uint32_t *>(g->buffers[GpuBufferPwrup].cpu);
    for(uint32_t i=0;i<4;++i)report.lock[i]=list[i];
    /* The microcode's own registers 0x0a4 and 0x401 to 0x403, where it saves them (gen80100_sqe.fw; microcode.c). */
    const auto *const record=static_cast<const volatile uint32_t *>(g->buffers[unsigned(GpuBufferRecord)+Desktop].cpu);
    report.level=record[0x10c/4];
    for(uint32_t i=0;i<3;++i)report.kept[i]=record[0x2a4/4+i];
    repairList(report);
    /* The switch is not what does it, or it does no harm. */
    if(!good(turnip::CheckBegun) || (good(turnip::CheckOther) && good(turnip::CheckBack) && !report.lost))return kIOReturnSuccess;
    if((status=check(report,turnip::CheckRepaired,Desktop)))return status;
    g->rings.stay();
    report.alone=1;
    return check(report,turnip::CheckAlone,Desktop);
}
/* From the Surface's own registers to a CP that may leave its ring, in the order of a8xx_hw_init. FIRST: the start, with what is made once and with
 * the checks; otherwise after a recovery, when all of the GPU has been without power and everything in memory is still there. */
uint32_t bring(turnip::Report &report,bool first)
{
    using namespace turnip;
    const Setup &setup=g->setup;
    const Bus &bus=setup.bus;
    IOReturn status=kIOReturnSuccess;
    const auto begin=[&](Step step,uint64_t value=0) {report.step=step;bus.step(bus.cookie,step,value);};

    memset(const_cast<void *>(g->buffers[GpuBufferPwrup].cpu),0,size_t(g->buffers[GpuBufferPwrup].bytes));
    barrier();
    begin(Hardware,setup.privilege);
    if(!bus.prepare(bus.cookie,setup.privilege))return fail(report,kIOReturnIOError);

    begin(Attach,report.ttbr0);
    const NativeAdrenoRingIo ringIo={nullptr,ringWrite,ringRead,ioBarrier,nullptr,fenceStatus,ringDelay,nullptr,nullptr};
    if(first && (status=g->rings.attach(ringIo,g->buffers,g->context.ttbr0())))return fail(report,status);
    g->rung=true;
    g->rings.restart();

    /* A830Cp::loadMicrocode and startRing: a8xx_hw_init has the same four, the ring's address last. */
    NativeAdrenoRing &ring=g->rings[A830Rings::Desktop];
    begin(Ring,ring.ringIova());
    if(ring.writeIndex() || ring.poisoned() || rd(A8XX_CP_RB_RPTR) || rd(A8XX_CP_RB_WPTR))
        return fail(report,kIOReturnNotReady,rd(A8XX_CP_RB_RPTR),rd(A8XX_CP_RB_WPTR));
    const auto wide=[](uint32_t reg,uint64_t value) {wr(reg,uint32_t(value));wr(reg+1,uint32_t(value>>32));};
    const auto reads=[](uint32_t reg,uint64_t value) {return rd(reg)==uint32_t(value) && rd(reg+1)==uint32_t(value>>32);};
    const uint64_t memptrs=ring.memptrsIova();
    wide(A8XX_CP_SQE_INSTR_BASE,GpuSqeIova);wide(A8XX_CP_AQE_INSTR_BASE_0,GpuAqeIova);
    wide(ring.regs().rptr_addr,memptrs+A830_MEMPTRS_RPTR);wide(ring.regs().bv_rptr_addr,memptrs+A830_MEMPTRS_BV_RPTR);
    wr(ring.regs().cntl,A830_CP_RB_CNTL_VALUE);
    wide(ring.regs().base,ring.ringIova());
    barrier();
    if(!reads(A8XX_CP_SQE_INSTR_BASE,GpuSqeIova) || !reads(A8XX_CP_AQE_INSTR_BASE_0,GpuAqeIova) || !reads(ring.regs().base,ring.ringIova()) ||
        !reads(ring.regs().rptr_addr,memptrs+A830_MEMPTRS_RPTR) || (rd(ring.regs().cntl)&0x3f3f)!=A830_CP_RB_CNTL_VALUE)
        return fail(report,kIOReturnIOError,rd(ring.regs().base),rd(ring.regs().cntl));

    begin(List);
    if(rd(A8XX_CP_APERTURE_CNTL_HOST))return fail(report,kIOReturnBusy);
    keepList(report,true);
    if((status=writeList(report,report.blind!=0)))return fail(report,status,report.listBytes);

    begin(Engine);
    wr(A8XX_CP_SQE_CNTL,A830_CP_SQE_CNTL_START);
    barrier();
    if((rd(A8XX_CP_SQE_CNTL)&3)!=A830_CP_SQE_CNTL_START)return fail(report,kIOReturnIOError,0,rd(A8XX_CP_SQE_CNTL));

    /* a8xx_cp_init; the words the Surface's driver has sent since its bring-up (GpuProtocol.h, initPackets), with this list's address. */
    begin(Init,GpuPwrupIova);
    uint32_t words[A830_CP_INIT_RING_DWORDS]={0},wptr=0,seen=0;
    if(AdrenoPM4Type7(A8XX_PM4_CP_THREAD_CONTROL,1,&words[0])!=AdrenoPM4Success ||
       AdrenoPM4Type7(A8XX_PM4_CP_ME_INIT,A830_CP_ME_INIT_DWORDS,&words[2])!=AdrenoPM4Success)return fail(report,kIOReturnIOError);
    words[1]=A830_CP_THREAD_CONTROL_INIT;
    words[3]=A830_CP_ME_INIT_FEATURES;words[4]=A830_CP_ME_INIT_HW_CONTEXTS;words[5]=A830_CP_ME_INIT_ERROR_DETECT;
    words[6]=A830_CP_ME_INIT_OPERATION_MODE;words[7]=uint32_t(GpuPwrupIova);words[8]=uint32_t(uint64_t(GpuPwrupIova)>>32);
    words[9]=A830_CP_ME_INIT_DYN_TRIPLETS;
    if((status=ring.submitRaw(words,A830_CP_INIT_RING_DWORDS,&wptr)))return fail(report,status,wptr);
    if((status=settled(wptr,&seen)))return fail(report,status,wptr,seen);

    begin(Normal);
    if(!bus.normal(bus.cookie))return fail(report,kIOReturnIOError);

    /* A page where programs' memory is, for the checks. The first two, before anything of a switch is set up. */
    if(first) {
        if((status=g->canvas.allocate(GpuPageSize,g->context.outputBits(),true)) || (status=g->canvas.makeWriteCombined()) ||
           (status=g->context.space().reserve(&g->canvasAt,GpuPageSize)) ||
           (status=g->context.space().map(&g->canvasAt,g->canvas,{ArmSmmu4KRead|ArmSmmu4KWrite,false})))return fail(report,status);
        pipeWrite(1,GmemSaveRestore,0);
        if((status=check(report,CheckPlain,A830Rings::Desktop)))return fail(report,status);
        pipeWrite(1,GmemSaveRestore,1);
        if((status=check(report,CheckSaves,A830Rings::Desktop)))return fail(report,status);
    } else pipeWrite(1,GmemSaveRestore,1);

    begin(List,1);
    if(rd(A8XX_CP_APERTURE_CNTL_HOST))return fail(report,kIOReturnBusy);
    keepList(report,false);
    if((status=writeList(report,false)))return fail(report,status,report.listBytes);

    /* a8xx_preempt_start, and the CP reads it to the end. */
    begin(Switching,report.listBytes);
    if((status=ring.begin()))return fail(report,status,ring.writeIndex());
    if((status=settled(ring.writeIndex(),&seen)))return fail(report,status,ring.writeIndex(),seen);

    if(first && (status=checksBegun(report)))return fail(report,status);
    return 0;
}
/* The GPU's counter at an instant of the CPU's. */
uint32_t paired(turnip::Report &report,A830ClockPair &pair)
{
    report.step=turnip::Clock;
    g->setup.bus.step(g->setup.bus.cookie,turnip::Clock,0);
    NativeAdrenoRing &ring=g->rings[A830Rings::Desktop];
    constexpr size_t at=GpuPageSize-sizeof(uint64_t);
    auto *slot=reinterpret_cast<volatile uint64_t *>(static_cast<volatile uint8_t *>(const_cast<void *>(g->buffers[GpuBufferScratch].cpu))+at);
    IOReturn status;
    uint32_t seen=0;
    if((status=a830PairClocks(ring,slot,GpuScratchIova+at,GpuNsToAbs(10000000),GpuNow,&pair)))return fail(report,status);
    if((status=settled(ring.writeIndex(),&seen)))return fail(report,status,ring.writeIndex(),seen);
    report.gpuClock=pair.gpu;report.cpuClock=pair.cpu;
    return 0;
}
/* Whether the CP has stood still for StandsNs with work on its rings and nothing busy behind it: A830Recovery::watchdogTick of upstream, which has
 * half a second for that. What a program computes for long is busy; what does not make room for another ring in time is overdue (A830Rings). */
enum : uint64_t {LookNs=250000000,StandsNs=5000000000};
bool stands(uint64_t now)
{
    auto &p=g->pace;
    if(g->rings.submitted()==g->rings.retired()) {p.armed=false;return false;}
    if(p.armed && now-p.at<GpuNsToAbs(LookNs))return false;
    p.at=now;
    /* Nearly every job is over before the second look. So the first one only takes the time, and no register is read, nor the GPU held for it (../GpuOff.h). */
    if(!p.armed) {p={};p.at=p.moved=now;p.armed=true;return false;}
    const Awake awake;
    if(!awake.ok)return now-p.moved>=GpuNsToAbs(StandsNs);
    const uint32_t ended=numbers(),read=rd(A8XX_CP_RB_RPTR),left=pipeRead(A8XX_PIPE_BR,A8XX_CP_IB1_REM_SIZE);
    const uint64_t commands=pipeRead(A8XX_PIPE_BR,A8XX_CP_IB1_BASE)|uint64_t(pipeRead(A8XX_PIPE_BR,A8XX_CP_IB1_BASE_HI))<<32;
    const bool same=ended==p.ended && read==p.read && left==p.left && commands==p.commands;
    p.ended=ended;p.read=read;p.left=left;p.commands=commands;
    if(!same || rd(A8XX_RBBM_STATUS)&A8XX_RBBM_STATUS_GPU_BUSY_IGN_AHB_CP)p.moved=now;
    return now-p.moved>=GpuNsToAbs(StandsNs);
}
}

namespace turnip {
uint32_t start(const Setup &setup,Report &report)
{
    report={};
    if(g)return fail(report,kIOReturnBusy);
    const Bus &bus=setup.bus;
    if(!bus.hold!=!bus.let || !bus.hold!=!bus.alive || !bus.hold!=!bus.done || !bus.rd || !bus.wr || !bus.mmu || !bus.mmuPut || !bus.mmuWide || !bus.delay || !bus.prepare || !bus.normal || !bus.healthy ||
        !bus.step || !setup.sqe || !setup.aqe || !setup.sqeBytes || !setup.aqeBytes)return fail(report,kIOReturnBadArgument);
    g=new Turnip;
    if(!g)return fail(report,kIOReturnNoMemory);
    g->setup=setup;
    IOReturn status=kIOReturnSuccess;
    const auto begin=[&](Step step,uint64_t value=0) {report.step=step;bus.step(bus.cookie,step,value);};

    begin(Tables);
    g->io={nullptr,SmmuBytes,smmuRead,nullptr,smmuWrite,smmuWide,ioBarrier};
    g->programmer={nullptr,&g->io,setup.id0,setup.id1,setup.id2,claim,program,route,verify,fault,disable,discard};
    NativeAdrenoGmuContextReport tables{};
    status=g->context.bringUp({&g->programmer,setup.bank,setup.asid,setup.slot,setup.lpacSlot,0,1,setup.privilege!=AllPrivilege},&tables);
    report.tablesStep=tables.step;report.streams=tables.streams;report.outputBits=tables.output_bits;
    report.mismatch=tables.program.mismatch;report.ttbr0=tables.program.want.ttbr0;
    if(status)return fail(report,status,tables.program.step,tables.program.fsr);
    if((status=g->context.buffers(g->buffers)))return fail(report,status);
    g->context.setPower({nullptr,smmuBegin,smmuEnd,smmuStill});

    begin(Microcode,setup.sqeBytes|uint64_t(setup.aqeBytes)<<32);
    const NativeAdrenoGpuBuffer &sqe=g->buffers[GpuBufferSqe],&aqe=g->buffers[GpuBufferAqe];
    if(setup.sqeBytes>sqe.bytes || setup.aqeBytes>aqe.bytes)return fail(report,kIOReturnBadArgument,setup.sqeBytes,setup.aqeBytes);
    memcpy(const_cast<void *>(sqe.cpu),setup.sqe,setup.sqeBytes);
    memcpy(const_cast<void *>(aqe.cpu),setup.aqe,setup.aqeBytes);

    if(const uint32_t code=bring(report,true))return code;
    g->context.space().release(&g->canvasAt);
    g->canvas.release();

    /* The SMMU's part for memory that is not there, now and with a record, not under the first program that has a texture of the kind. */
    begin(Discard);
    if((status=g->context.space().reserve(&g->hollow,GpuPageSize)) || (status=g->context.space().hollow(&g->hollow)))return fail(report,status);
    report.loses=g->loses;

    A830ClockPair pair{};
    if(const uint32_t code=paired(report,pair))return code;

    begin(Core,pair.gpu);
    GpuDeviceConfig config{};
    config.rings=&g->rings;config.space=&g->context.space();config.output_bits=g->context.outputBits();config.render_reserve=setup.reserve;
    config.power={nullptr,acquire,release,awake,placed,polled,ringFailed,logLine};
    GpuInfo &info=config.info;
    info.chip_id=setup.chip;info.flags=GpuInfoCached;
    info.gmem_base=setup.gmemBase;info.gmem_bytes=setup.gmemBytes;info.uche_trap_base=setup.trapBase;
    info.highest_bank_bit=setup.highestBankBit;info.ubwc_swizzle=setup.swizzle;info.ubwc_version=setup.ubwc;
    info.macrotile_mode=setup.macrotile;info.cores=setup.cores;
    /* The most that a program is promised for one buffer (maxBufferLength). Its side of TurnipMetal asks for whole pieces of 16 KB (backend/memory.cc, allocateWhole), so the
     * promise is a multiple of them: 4 GiB less 4 KB, the most that the kernel's side takes, became 4 GiB there and was refused (27.3-1.0.21). */
    constexpr uint64_t Piece=16384;
    info.max_bo_bytes=GpuMemoryMaxBytes&~(Piece-1);info.budget_bytes=setup.budget;
#ifndef GPU_HOST_TEST
    status=GpuStart(&g->device,static_cast<IOService *>(setup.service),config);
#else
    config.services=hostServices;
    status=g->device.start(config);
#endif
    if(status)return fail(report,status);
    g->core=true;
    g->device.setClock(pair.gpu,pair.cpu);
    g->device.whenNoticed(noticed);
    g->device.whenHanded(handed);
    g->ticked=GpuNow();
    g->running=true;
    begin(Running);
    return 0;
}

void rest(uint32_t ms)
{
    if(!g) {GpuSleepUs(ms*1000);return;}
    g->nap.rest(ms);
}
bool lifted() {return g && g->running && g->nap.called();}
bool calling() {return g && g->running && g->nap.calling();}
uint32_t sinceLift()
{
    const uint64_t from=g?__atomic_load_n(&g->lift.from,__ATOMIC_ACQUIRE):0,now=GpuNow();
    return from && now>from?uint32_t(GpuAbsToNs(now-from)/1000):0;
}
uint32_t lifts() {return g?__atomic_load_n(&g->lift.count,__ATOMIC_RELAXED):0;}
void hurry()
{
    if(g)g->nap.call();
}
Wakes wakes() {return g?g->wake.all:Wakes{};}
bool doze() {return g && g->running && !g->halted && g->nap.begin();}
bool quiet(uint32_t ms) {return g && g->nap.quiet(ms);}
uint32_t alone()
{
    const uint64_t last=g?__atomic_load_n(&g->lift.last,__ATOMIC_ACQUIRE):0,now=GpuNow();
    const uint64_t us=last && now>last?GpuAbsToNs(now-last)/1000:last?0:~0u;
    return us<~0u?uint32_t(us):~0u;
}

bool round()
{
    if(!g || !g->running)return false;
    lineWatched();
    /* What a fence interrupt would do (Adreno830Start.cpp, fenceSignalled and irqRetire), and A830Rings::look for a switch. */
    g->rings.look();
    if(g->rings.refused()) {
        /* A write is waiting for a GPU that is off. With a vote it is on, and takes it. */
        const Awake awake;
        if(awake.ok)g->rings.look();
    }
    g->device.completed();
    g->device.retired();
    const uint64_t now=GpuNow()+lateBy;
    if(now-g->ticked>=GpuNsToAbs(1000000000)) {g->ticked=now;g->device.tick();}
    g->hang=g->failed || g->rings.failed()?RingFailed:g->rings.overdue(now)?Overdue:stands(now)?StoodStill:NoHang;
    return !g->hang;
}

Hang hang() {return g?g->hang:NoHang;}
Trouble trouble()
{
    if(!g || (!g->failed && !g->rings.failed()))return {};
    uint32_t ring;
    const NativeAdrenoRingTrouble &t=g->rings.trouble(&ring);
    return t.why?Trouble{t.why,ring,t.reg,t.value,t.us}:Trouble{7,ring,0,0,0};
}

void halt(bool powered)
{
    if(!g || !g->running || g->halted)return;
    auto &l=g->line;
    g->halted=true;
    /* No job goes on a ring any more, and the rings leave their registers alone. */
    g->device.halt(true);
    __atomic_store_n(&l.barred,1u,__ATOMIC_SEQ_CST);
    l.before=__atomic_exchange_n(&l.how,uint32_t(HeedNot),__ATOMIC_ACQ_REL);
    if(l.listens)g->setup.bus.silence(g->setup.bus.cookie);
    l.listens=false;
    if(powered)hush();
    /* On another CPU, with its interrupts off: it is a matter of microseconds. */
    while(__atomic_load_n(&l.inside,__ATOMIC_SEQ_CST))delay(1);
}

void rests(bool on) {if(g)g->rings.rests(on);}
void naps(uint32_t us) {if(g)g->rings.nap(us);}

uint32_t revive(bool blame,Report &report,Given &given)
{
    report={};given={};
    if(!g || !g->halted || g->stopped)return fail(report,kIOReturnNotReady);
    /* The order of A830Recovery::recoverLocked: what the GPU was at leaves the records, and who is to blame leaves the queue, before the CP runs
     * again. Everybody else's jobs are put back on the rings at the end. */
    g->rings.wipe();
    given.skipped=g->device.rewind(blame,&given.again);
    if(const uint32_t code=bring(report,false))return code;
    A830ClockPair pair{};
    if(const uint32_t code=paired(report,pair))return code;
    g->device.setClock(pair.gpu,pair.cpu);
    g->failed=false;g->hang=NoHang;g->pace.armed=false;g->halted=false;
    auto &l=g->line;
    __atomic_store_n(&l.barred,0u,__ATOMIC_SEQ_CST);
    if(l.before!=HeedNot)(void)heed(Heed(l.before));         /* if it fails, it says so in fault, and all goes on by looking */
    report.step=Running;
    g->nap.rouse();                                     /* before retired(), which gives the GPU what has been waiting */
    g->device.halt(false);
    g->device.retired();
    return 0;
}

uint32_t heed(Heed how)
{
    if(!g || !g->running)return uint32_t(kIOReturnNotReady);
    auto &l=g->line;
    const Bus &bus=g->setup.bus;
    const Awake awake;
    if(!awake.ok)return uint32_t(kIOReturnNotResponding);
    if(how==HeedNot) {
        /* The line stays with the controller: the GPU just does not raise it. */
        if(__atomic_exchange_n(&l.how,uint32_t(HeedNot),__ATOMIC_ACQ_REL)!=HeedNot)hush();
        return 0;
    }
    if(__atomic_load_n(&l.fault,__ATOMIC_ACQUIRE))return uint32_t(kIOReturnNotPermitted);
    if(__atomic_load_n(&l.how,__ATOMIC_ACQUIRE)!=HeedNot) {
        /* An end that was heard while it was otherwise would count as one of the new kind, and a late one. */
        if(__atomic_exchange_n(&l.how,uint32_t(how),__ATOMIC_ACQ_REL)!=uint32_t(how))__atomic_store_n(&l.seen,uint64_t(0),__ATOMIC_RELEASE);
        return 0;
    }
    if(!bus.listen || !bus.silence)return uint32_t(kIOReturnUnsupported);
    if(rd(A8XX_RBBM_INT_0_MASK))return uint32_t(kIOReturnBusy);     /* somebody else's */
    if(!l.retire && !(l.retire=GpuCallAllocate([](void *,void *) {if(g->running)g->device.retired();},nullptr)))return uint32_t(kIOReturnNoMemory);
    /* What the GPU has raised unheard until now is forgotten before anything can hear it. */
    wr(A8XX_RBBM_INT_CLEAR_CMD,LineBits);
    barrier();
    l.idle=0;l.alone=false;l.from=l.ends=l.heard.ends;l.past=l.heard.lost;l.numbers=numbers();
    __atomic_store_n(&l.seen,uint64_t(0),__ATOMIC_RELEASE);
    __atomic_store_n(&l.how,uint32_t(Listen),__ATOMIC_RELEASE);
    if(!l.listens) {
        if(!bus.listen(bus.cookie,raised,nullptr)) {giveUp(NoLine);return uint32_t(kIOReturnUnsupported);}
        l.listens=true;
    }
    wr(A8XX_RBBM_INT_0_MASK,LineBits);
    barrier();
    if(rd(A8XX_RBBM_INT_0_MASK)!=LineBits) {giveUp(NotTaken);return uint32_t(kIOReturnIOError);}
    /* Another word if the handler has given it up meanwhile. */
    uint32_t still=Listen;
    __atomic_compare_exchange_n(&l.how,&still,uint32_t(how),false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    return __atomic_load_n(&l.fault,__ATOMIC_ACQUIRE)?uint32_t(kIOReturnIOError):0;
}

Heard heard()
{
    if(!g)return {};
    Heard all=g->line.heard;
    all.heed=__atomic_load_n(&g->line.how,__ATOMIC_ACQUIRE);
    all.fault=__atomic_load_n(&g->line.fault,__ATOMIC_ACQUIRE);
    return all;
}

void faulted(uint64_t address) {if(g && g->running)g->device.faulted(address);}

void price(bool on) {gpuPrice.turn(on);}
size_t price(char *text,size_t room) {return gpuPrice.tell(text,room);}
uint32_t pending() {return g && g->running?g->rings.submitted()-g->rings.retired():0;}

size_t describe(char *out,size_t size) {return g && g->core?g->device.describe(out,size):0;}

void stop()
{
    if(!g || g->stopped)return;
    __atomic_store_n(&g->stopped,true,__ATOMIC_SEQ_CST);g->running=false;
    g->nap.rouse();
    /* First of all nobody is called any more: the line at the controller, then the GPU's part, while its registers may still be touched. */
    if(g->line.listens) {
        __atomic_store_n(&g->line.how,uint32_t(HeedNot),__ATOMIC_RELEASE);
        g->setup.bus.silence(g->setup.bus.cookie);
        hush();
    }
    /* The rings make their lock in attach(), and a start can end before it: 27.3-0.0.16 took the lock all the same, which on the Surface
     * is a store to address 0 and a reset without a record. */
    if(g->rung)g->rings.stop();
    if(g->core)g->device.lose();                       /* says so in the log, which is still open */
    __atomic_store_n(&g->closed,1u,__ATOMIC_SEQ_CST);
    for(unsigned i=0;i<100000 && __atomic_load_n(&g->inside,__ATOMIC_SEQ_CST);++i)delay(10);
}
Load load()
{
    if(!g || !g->running)return {};
    /* Not rings.retired(): that is one less for as long as the CP goes from one ring to another, so that the GPU counts as busy. Whoever subtracts two of these would find four
     * billion jobs in such a moment. */
    return {uint32_t(GpuAbsToNs(g->rings.worked())/1000),numbers(),g->device.served()};
}

uint32_t switched()
{
    if(!g || !g->running)return 0;
    uint32_t all=0;
    for(const uint32_t &count:g->rings.switches().counts)all+=__atomic_load_n(&count,__ATOMIC_RELAXED);
    return all;
}

size_t busyWith(char *out,size_t size) {return g && g->running?g->device.busyWith(out,size):0;}

uint32_t showOpen(uint64_t physical,uint32_t width,uint32_t height,uint32_t row)
{
    if(!g || !g->running)return uint32_t(kIOReturnNotReady);
    auto &s=g->show;
    if(s.client)return uint32_t(kIOReturnBusy);
    const uint64_t one=uint64_t(height)*row,both=2*one;
    if(!physical || physical%GpuPageSize || one%GpuPageSize || row%64 || row<width*4 || !width || !height)return uint32_t(kIOReturnBadArgument);
    /* The display reads the memory itself, past the CPU's caches: nothing of a picture may stay in them. */
    IOMemoryDescriptor *memory=hostOrPhysical(physical,both);
    if(!memory)return uint32_t(kIOReturnNoMemory);
    const unsigned bits=g->context.outputBits();
    GpuSpace &space=g->context.space();
    IOReturn status=s.pictures.import(memory,0,size_t(both),bits);
    memory->release();
    if(status || (status=s.pictures.wire()) || (status=space.reserve(&s.at,both)) ||
       (status=space.map(&s.at,s.pictures,{ArmSmmu4KRead|ArmSmmu4KWrite,false})) ||
       (status=s.page.allocate(GpuPageBytes,bits,true)) ||
       (status=s.words.allocate(GpuPageSize,bits,true)) || (status=s.words.makeWriteCombined()))return uint32_t(status);
    /* A render server's: its jobs go with WindowServer's, and hanging the GPU does not shut it out. */
    GpuConnection *client=g->device.open(static_cast<GpuPage *>(s.page.mapping()),nullptr,0,"display",true);
    if(!client)return uint32_t(kIOReturnNoMemory);
    s.wordsAt.owner=client->id;
    if((status=space.reserve(&s.wordsAt,GpuPageSize)) || (status=space.map(&s.wordsAt,s.words,{ArmSmmu4KRead,false})) ||
       (status=g->device.createQueue(client,&s.queue)))return uint32_t(status);
    s.width=width;s.height=height;s.row=row;
    s.client=client;
    return 0;
}

uint32_t show(void *memory,uint64_t offset,uint32_t picture,int right,int down,const Placed *placed)
{
    if(!g || !g->running)return ShowLost;
    auto &s=g->show;
    if(!s.client || picture<1 || picture>2 || right<=-64 || right>=64 || down<=-64 || down>=64)return ShowRefused;
    if(const int last=shown();last<=0)return last?uint32_t(ShowLost):uint32_t(ShowBusy);
    const uint64_t bytes=uint64_t(s.height)*s.row;
    Place place={0,0,s.width,s.height,s.row,s.width,s.height};
    if(placed) {
        const auto &f=*placed;
        /* The blitter takes rows of 64 bytes times something, from such an address on. */
        if(!f.width || !f.height || f.width>=1u<<14 || f.height>=1u<<14 || !f.shownWidth || !f.shownHeight || f.shownWidth>s.width || f.shownHeight>s.height ||
           f.left>s.width-f.shownWidth || f.top>s.height-f.shownHeight ||
           f.row<uint64_t(f.width)*4 || f.row>=1u<<20 || (f.row | offset)&63)return ShowRefused;
        place={f.left,f.top,f.width,f.height,f.row,f.shownWidth,f.shownHeight};
    }
    GpuBoCreated from{};
    if(g->device.adoptSurface(s.client,static_cast<IOMemoryDescriptor *>(memory),offset,uint64_t(place.height)*place.row,&from))return ShowRefused;
    /* Two places for the commands, though the copy before has ended: the GPU may have read ahead. */
    constexpr uint32_t room=GpuPageSize/8;
    const uint32_t turn=s.turn++&1;
    auto *const words=static_cast<uint32_t *>(s.words.mapping())+turn*room;
    const uint32_t count=frameWords(words,room,from.iova,s.at.iova+(picture-1)*bytes,s.width,s.height,s.row,g->setup.caches,right,down,place);
    barrier();
    /* It only reads the frame. That it counts as a writer has whoever draws to it next wait for the copy. */
    const struct {GpuSubmit submit;GpuIb ib;GpuSurfaceUse use;} request={{s.queue.handle,1,1,0,0},
        {s.wordsAt.iova+turn*room*4,count,GpuIbBegins},{from.handle,GpuSurfaceRead|GpuSurfaceWrite,0}};
    static_assert(sizeof request==sizeof(GpuSubmit)+sizeof(GpuIb)+sizeof(GpuSurfaceUse));
    uint64_t value=0;
    const IOReturn status=count>room?kIOReturnNoResources:g->device.submit(s.client,&request,sizeof request,&value);
    (void)g->device.closeHandle(s.client,from.handle);  /* the job keeps the surface */
    if(status)return status==kIOReturnNotResponding?ShowLost:ShowRefused;
    s.value=value;
    return ShowTaken;
}

int shown()
{
    if(!g || !g->running || !g->show.client)return -1;
    const auto &s=g->show;
    const auto done=[&] {return s.client->slots.load(s.queue.value_slot)>=s.value;};
    if(!done()) {
        /* As whoever waits in the core does without an interrupt (GpuDevice::sleep). */
        g->rings.look();
        g->device.retired();
        g->device.completed();
        if(!done())return g->device.lost()?-1:0;
    }
    return s.value && s.client->slots.load(s.queue.fault_slot)>=s.value?-1:1;
}

#ifdef GPU_HOST_TEST
/* A job without commands, for the ring RING as the core's scheduler gives it out; and the last one of that ring that is done. */
GpuDevice *lateDevice() {return &g->device;}
int lateJob(uint32_t ring,uint32_t *number) {return g->rings.submit(ring,ring+1,nullptr,0,number);}
uint32_t lateDone(uint32_t ring) {return g->rings.completed(ring);}
bool lateOverdue(uint64_t ns) {return g->rings.overdue(GpuNow()+GpuNsToAbs(ns));}
/* What a program's thread may still ask after stop(). */
int lateRead(uint32_t reg,uint32_t *value) {return ringRead(nullptr,reg,value);}
int lateWrite(uint32_t reg,uint32_t value) {return ringWrite(nullptr,reg,value);}
int lateTlb(uint32_t at,uint64_t value) {return smmuWide(nullptr,at,value) | smmuWrite(nullptr,at,uint32_t(value));}
void lateLog(const char *line) {logLine(line);}
#endif

bool running() {return g && g->running;}

bool drawn(const void *surface,uint64_t ns)
{
    if(!g || !g->running)return true;
    GpuRun run{};
    return g->device.waitSurface(surface,GpuNow()+GpuNsToAbs(ns),&run)!=kIOReturnTimeout;
}

#ifdef KERNEL
int client(const Open &open)
{
    if(!open.handler || !open.provider || !open.task)return kIOReturnBadArgument;
    *open.handler=nullptr;
    if(!running())return kIOReturnNotReady;
    IOUserClient *made=nullptr;
    const IOReturn status=GpuNewUserClient(static_cast<IOService *>(open.provider),static_cast<task_t>(open.task),open.security,open.type,
        static_cast<OSDictionary *>(open.properties),&made);
    *open.handler=made;
    return status;
}
#endif
}
