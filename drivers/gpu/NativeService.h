// SPDX-License-Identifier: MIT
// Stage 1 of the native route: the kernel side of the interface that Mesa's
// Adreno driver speaks on Darwin. NativeAdrenoABI.h beside this file is an
// unchanged copy of upstream eaa3489 third_party/snapdragon-hackintosh/stage1-kc/native-gpu (MIT): the
// Surface's kernel sources are built from this folder alone, and
// tests/test_pm4.py holds the two files equal. Only what a single client needs to draw
// off screen: buffers of its own, mapped where it asks inside the window of
// GpuNative.h, and command buffers. Until rc21 those had completed before the
// call returned; since rc22 the call returns a fence and WaitFence waits.
// No host import, no queues, no preemption, no cached pages.
//
// The memory comes from BACKING, so that the same code runs in the kernel
// and under the host stand-in. One caller at a time: the client serializes.
#pragma once
#include "MetalBridge.h"
#include "NativeAdrenoABI.h"

namespace m7 {
// The IOReturn values this file answers with.
namespace native {
enum : int { Done=0, NoMemory=int(0xe00002bd), NoResources=int(0xe00002be), BadArgument=int(0xe00002c2),
             Unsupported=int(0xe00002c7), IOError=int(0xe00002ca), Busy=int(0xe00002d5), NotReady=int(0xe00002d8),
             Refused=int(0xe00002e2), Timeout=int(0xe00002d6) };
constexpr unsigned chip=0x44070031;         // Mesa's id of the Adreno X2-85
// The client's part of the window of GpuNative.h (4 GiB since 27.3-0.0.10; this file is also built without that one,
// and native/kmd_host.cpp holds the two together).
constexpr uint64_t windowStart=0x40100000, windowBytes=(4ull<<30)-0x100000;
constexpr uint64_t mostBytes=256ull<<20;    // one buffer (64 MiB until rc18)
constexpr unsigned mostBuffers=2048, mostCalls=128, mostWords=0xfffff;
constexpr unsigned StageMethod=0x1001;     // rc7: beside the methods of NativeAdrenoABI.h, for the test tool
// rc14: pages a client lends (BoImport), at most this much at a time.
// 768 MiB until rc18, of a window of 1 GiB; 1536 MiB until 27.3-0.0.10. Since 27.3-0.0.11 a texture over an IOSurface is the
// surface's own pages and no second image, so what WindowServer held as its own (1161 MiB of such textures in 27.3-0.0.10's
// run) is lent instead. Upstream's driver has no limit of its own beside the address window; this one leaves 1 GiB of ours.
constexpr uint64_t mostBorrowed=3072ull<<20;
// rc23: an application's part of the address space (GpuNative.h, which this
// file is also built without; trial.cpp and kmd_host.cpp hold them together),
// and the memory that all of them together may have of the kernel, in MiB.
constexpr uint64_t appBytes=2ull<<30;
constexpr uint64_t appStart(unsigned app) {return (5ull+2*(app-1))<<30;}
constexpr unsigned appsMiB=4096;
// rc19: why a request for memory was refused (NativeStats::RefusedWhy).
enum : unsigned { TooBig=1, NoSlot=2, NoPages=4, LentFull=8, NotPinned=16, NotMapped=32 };
}

template<class Backing> struct NativeService {
    struct Buffer {
        void *memory;
        uint32_t bytes;
        uint64_t iova;
        bool used, write, lost;
        // rc14: the client's own pages, pinned (BoImport), and how they are
        // kept in step with the CPU's caches (borrowMode() when they were
        // taken). VIEW is where the kernel reaches them to clean the caches.
        bool borrowed, readOnly;
        uint8_t how;
        void *view;
    };
    Broker *bridge=nullptr;
    Backing backing{};
    Buffer *buffers=nullptr;        // native::mostBuffers of them, from the client
    NativeCall *scratch=nullptr;    // native::mostCalls, for one submission: not on the kernel stack
    unsigned live=0, lost=0, fence=0, lent=0;
    bool reached=false;             // rc23: something of this application was mapped
    unsigned app=0;                 // rc23: 0 for WindowServer and the test tool, otherwise the place in NativeApps
    uint64_t wired=0, peak=0, borrowedBytes=0;
    unsigned counts[24]{};

    const NativeGate *gate() const {return bridge && bridge->trace.data ? bridge->trace.data->gate:nullptr;}
    // rc19: a request for memory that is refused is counted with its reason
    // and size, and what the client holds is kept for the journal.
    NativeApps::App *self() const {return app && bridge && bridge->trace.data ? &bridge->trace.data->apps.app[app-1]:nullptr;}
    int refuse(unsigned why,uint64_t bytes,int code) {
        if (auto *a=self()) {__atomic_add_fetch(&a->refused,1u,__ATOMIC_RELAXED);return code;}
        if (bridge && bridge->trace.data) {
            auto &v=bridge->trace.data->native.v;
            ++v[NativeStats::Refused];
            v[NativeStats::RefusedWhy]|=why;
            const uint64_t mib=(bytes+0xfffff)>>20;
            if (v[NativeStats::MostAsk]<mib) v[NativeStats::MostAsk]=mib>0xffffffffull ? 0xffffffffu:unsigned(mib);
        }
        return code;
    }
    void holds() {
        if (!bridge || !bridge->trace.data) return;
        if (auto *a=self()) {Broker::store(a->ownMiB,unsigned((wired+0xfffff)>>20));Broker::store(a->lentMiB,unsigned(borrowedBytes>>20));return;}
        auto &v=bridge->trace.data->native.v;
        v[NativeStats::Live]=live;
        v[NativeStats::OwnMiB]=unsigned(wired>>20);
        v[NativeStats::LentMiB]=unsigned(borrowedBytes>>20);
    }
    // The lease of the display's GPU service, for at most 16 ms of waiting.
    // rc22: a few times that for memory. A frame of the display that needs the
    // GPU for itself waits for what is submitted, and a buffer that cannot
    // leave the window meanwhile would keep its pages for good.
    struct Lease {
        Broker *b;
        bool held;
        explicit Lease(Broker *broker,unsigned tries=1) : b(broker), held(false) {
            while (b && !held && tries--) {
                held=b->enter(16000,b->queued);
                const unsigned state=Broker::read(b->state);
                if (state!=Broker::Open && state!=Broker::Leased) break;
            }
        }
        ~Lease() {if (held) b->release();}
        Lease(const Lease &)=delete;
        Lease &operator=(const Lease &)=delete;
    };
    Buffer *find(uint64_t handle) {
        if (!buffers || !handle || handle>native::mostBuffers) return nullptr;
        auto *b=buffers+(handle-1);
        return b->used && !b->lost ? b:nullptr;
    }
    // 27.3-0.0.10: run by run, as upstream walks them (X1EAdrenoService.cpp,
    // x1e_raw::Map::build). IOMemoryDescriptor::getPhysicalSegment() counts
    // every page up to the end of the contiguous run it is asked about, so that
    // asking for each page took a time that grew with the square of the run.
    struct Pages {
        NativeService *self;
        Buffer *buffer;
        uint64_t from=0,pa=0,run=0;
        static uint64_t at(void *who,unsigned offset) {
            auto *p=static_cast<Pages *>(who);
            if (offset>=p->buffer->bytes) return 0;
            if (offset<p->from || offset-p->from>=p->run) {
                p->from=offset;p->run=0;
                p->pa=p->self->backing.phys(p->buffer->memory,offset,p->run);
                if (!p->pa) p->run=0;
            }
            return p->run ? p->pa+(offset-p->from):0;
        }
    };
    // 27.3-0.0.10: a step of making a buffer of WindowServer's that took 5 ms or
    // more, with its pages: with 27.3-0.0.9 lending a surface took 16 on
    // average, and nothing said which step.
    void slow(unsigned kind,uint64_t &begin,unsigned bytes) {
        const uint64_t end=backing.now();
        const uint64_t us=(end-begin)/1000;
        begin=end;
        if (!app && bridge->trace.data && bridge->trace.stamp)
            Broker::stalled(bridge->trace.data->stalls,kind,bridge->trace.stamp(),us>~0u ? ~0u:unsigned(us),bytes>>12);
    }
    // Memory for an application, on top of what all of them have. Two that ask
    // at once may both be let in: a bound against running away, not a budget.
    bool affords(uint64_t bytes) const {
        if (!app) return true;
        uint64_t mib=(bytes+0xfffff)>>20;
        for (const auto &a:bridge->trace.data->apps.app) mib+=Broker::read(a.ownMiB);
        return mib<=native::appsMiB;
    }
    unsigned mapped(const NativeGate *g,uint64_t iova,unsigned bytes,unsigned access,void *who) {
        reached=true;
        return app ? g->appMap(bridge->context,app,iova,bytes,access,&Pages::at,who):
                     g->map(bridge->context,iova,bytes,access,&Pages::at,who);
    }
    unsigned unmapped(const NativeGate *g,const Buffer &b) {
        return app ? g->appUnmap(bridge->context,app,b.iova,b.bytes):g->unmap(bridge->context,b.iova,b.bytes);
    }
    static int result(unsigned gateCode) {
        return gateCode==0 ? native::Done:gateCode==1 ? native::BadArgument:gateCode==2 ? native::NotReady:gateCode==4 ? native::Busy:native::IOError;
    }
    // A buffer leaves the window before its pages go back. If that cannot be
    // shown, the pages stay wired for good: the GPU may still reach them.
    void drop(Buffer &b) {
        bool gone=!b.iova;
        if (!gone) {
            Lease lease(bridge,12);
            const auto *g=gate();
            gone=lease.held && g && unmapped(g,b)==0;
        }
        settle(b,gone);
    }
    void settle(Buffer &b,bool gone) {
        if (gone) {
            if (b.borrowed) {
                // What the GPU wrote last is in memory; no line of the CPU's may hide it.
                if (b.view && b.write) backing.sync(b.view,b.bytes);
                backing.giveBack(b.memory,b.view,b.readOnly);
                borrowedBytes-=b.bytes;
                --lent;
            } else {
                backing.free(b.memory);
                wired-=b.bytes;
            }
            b={};
            --live;
            holds();
        } else {
            b.lost=true;
            ++lost;
        }
    }
    // rc23. An application leaves with all it had. What it submitted ends first
    // (WindowServer's frames go on meanwhile), then its part of the address space
    // goes at once, then the pages. False: that could not be shown, and the
    // pages and the place stay taken.
    bool closeApp() {
        if (!buffers || !bridge || !bridge->trace.data) return true;
        const NativeAdrenoAbiWaitFence last{__atomic_load_n(&fence,__ATOMIC_ACQUIRE),100000000ull};
        for (unsigned i=0;i<50 && waitFence(&last)==native::Timeout;i++) {}
        bool gone=!reached;
        for (unsigned i=0;!gone && i<200;i++) {
            Lease lease(bridge);
            const auto *g=gate();
            if (!g || !bridge->context) break;
            if (!lease.held) {if (!alive()) break;continue;}
            const unsigned code=g->appLeave(bridge->context,app);
            gone=!code;
            if (code!=4) break;
        }
        for (unsigned i=0;i<native::mostBuffers;i++) if (buffers[i].used) {
            if (gone) buffers[i].lost=false;
            if (!buffers[i].lost) settle(buffers[i],gone);
        }
        return gone;
    }
    void close() {
        if (!buffers) return;
        // What the client had submitted still reads its buffers.
        for (unsigned i=0;i<20;i++) {
            Lease lease(bridge);
            const auto *g=gate();
            if (!g || !bridge->context) break;
            if (!lease.held) {if (!alive()) break;continue;}
            (void)g->drain(bridge->context);
            break;
        }
        for (unsigned i=0;i<native::mostBuffers;i++) if (buffers[i].used && !buffers[i].lost) drop(buffers[i]);
    }
    bool alive() const {
        const unsigned state=Broker::read(bridge->state);
        return (state==Broker::Open || state==Broker::Leased) && !Broker::read(bridge->p.error) && !Broker::read(bridge->closing);
    }
    // rc22. Until FENCE has ended, at most TIMEOUT nanoseconds and 100 ms. Not
    // under the client's lock, and not with the lease held: others submit
    // meanwhile. Whoever waits also notes what has ended.
    int waitFence(const NativeAdrenoAbiWaitFence *q) {
        if (!bridge || !bridge->trace.data) return native::NotReady;
        if (!q || q->fence>__atomic_load_n(&fence,__ATOMIC_ACQUIRE)) return native::BadArgument;
        auto &view=bridge->trace.data->view;
        const auto ended=[&] {return int(Broker::read(view.done)-uint32_t(q->fence))>=0;};
        if (!q->fence || ended()) return native::Done;
        const uint64_t begin=backing.now(),most=q->timeout_ns<100000000ull ? q->timeout_ns:100000000ull;
        int code=native::Timeout;
        for (;;) {
            if (!alive()) {code=ended() ? native::Done:native::IOError;break;}
            if (bridge->take(Broker::Open,Broker::Leased)) {
                const auto *g=gate();
                if (g && bridge->context) (void)g->poll(bridge->context);
                bridge->release();
            }
            if (ended()) {code=native::Done;break;}
            if (backing.now()-begin>=most) break;
            backing.nap(200);
        }
        if (most && !app) {
            const unsigned us=unsigned((backing.now()-begin)/1000);
            bridge->count(NativeStats::Waits);
            bridge->count(NativeStats::WaitUs,us);
            __atomic_add_fetch(&view.waited,us,__ATOMIC_RELAXED);
        }
        return code;
    }
    // rc23. An application's submission waits here for its turn (GpuTrial.h: two
    // of one application in the ring, three of all), without the lease. It does
    // not wait for a frame of the desktop, and is not counted as WindowServer's.
    int submitApp(const NativeCall *calls,unsigned count,NativeAdrenoAbiSubmitReply *r) {
        syncBorrowed(false);
        unsigned done=0,code=4;
        for (unsigned i=0;i<200 && code==4;i++) {
            if (i) backing.nap(500);
            if (!alive()) return native::IOError;
            Lease lease(bridge);
            if (!lease.held) continue;
            const auto *g=gate();
            if (!g) return native::NotReady;
            code=g->appSubmit(bridge->context,app,calls,count,&done);
            if (code==4 && !i) __atomic_add_fetch(&bridge->trace.data->apps.turns,1u,__ATOMIC_RELAXED);
        }
        if (done) __atomic_store_n(&fence,done,__ATOMIC_RELEASE);
        if (code) return result(code);
        if (cleans()) {
            const NativeAdrenoAbiWaitFence all{done,100000000ull};
            int ended=native::Timeout;
            for (unsigned i=0;i<100 && ended==native::Timeout;i++) ended=waitFence(&all);
            if (ended) return ended;
        }
        syncBorrowed(true);
        r->fence=done;
        return native::Done;
    }
    static const NativeAdrenoAbiWaitFence *waits(const void *in,size_t inBytes) {
        const auto *h=static_cast<const uint32_t *>(in);
        return in && inBytes>=8+sizeof(NativeAdrenoAbiWaitFence) && h[0]==0x4e544e4cu && h[1]==NativeAdrenoMethodWaitFence ?
            reinterpret_cast<const NativeAdrenoAbiWaitFence *>(h+2):nullptr;
    }
    // rc14. How borrowed pages are kept in step with the CPU's caches: 0 they
    // are not offered, 1 the kernel cleans their lines before every submission
    // and after it, 2 their leaves go through the caches and nothing is cleaned.
    // 3 is the test tool's control: neither, so that what goes wrong without
    // them can be seen. The driver is never run with it.
    unsigned borrowMode() const {return bridge && bridge->trace.data ? Broker::read(bridge->trace.data->nativeBorrow):0;}
    void syncBorrowed(bool written) {
        if (!lent) return;
        unsigned ranges=0;
        for (unsigned i=0;i<native::mostBuffers;i++) {
            auto &b=buffers[i];
            if (b.used && !b.lost && b.borrowed && b.how==1 && b.iova && b.view && (!written || b.write)) {backing.sync(b.view,b.bytes);++ranges;}
        }
        if (bridge->trace.data && !app) bridge->trace.data->native.v[NativeStats::Syncs]+=ranges;
    }
    bool cleans() const {
        for (unsigned i=0;lent && i<native::mostBuffers;i++) if (buffers[i].used && buffers[i].borrowed && buffers[i].how==1) return true;
        return false;
    }
    template<class T> static const T *input(const void *in,size_t bytes) {
        return in && bytes>=sizeof(T) ? static_cast<const T *>(in):nullptr;
    }
    template<class T> static T *output(void *out,size_t *bytes) {
        if (!out || !bytes || *bytes<sizeof(T)) return nullptr;
        memset(out,0,sizeof(T));
        *bytes=sizeof(T);
        return static_cast<T *>(out);
    }
    int call(unsigned method,const void *in,size_t inBytes,void *out,size_t *outBytes) {
        if (!bridge || !buffers || !scratch) return native::NotReady;
        if (method<24) ++counts[method];
        switch (method) {
        case NativeAdrenoMethodQuery: {
            auto *r=output<NativeAdrenoAbiParams>(out,outBytes);
            if (!r) return native::BadArgument;
            r->abi_version=NativeAdrenoAbiVersion;
            r->input_bits=32;r->output_bits=36;
            r->max_bo_bytes=native::mostBytes;
            // rc14: the client's own pages as buffers, once the test tool has chosen how.
            r->flags=borrowMode() ? NativeAdrenoParamsHostImport:0;
            return native::Done;
        }
        case NativeAdrenoMethodGetDeviceInfo: {
            auto *r=output<NativeAdrenoAbiDeviceInfo>(out,outBytes);
            if (!r) return native::BadArgument;
            r->chip_id=native::chip;
            r->gmem_bytes=3*5376*1024;          // three slices, measured on the Surface
            r->gmem_base=0x04000000;            // UCHE_CCHE_GC_GMEM_RANGE_MIN of the bring-up; unused on this generation
            r->uche_trap_base=0x1fffffffff000ull;
            r->va_start=app ? native::appStart(app):native::windowStart;
            r->va_size=app ? native::appBytes:native::windowBytes;
            // rc9: this platform's own, as Linux has them for "qcom,glymur" and as
            // stage 10 of GpuNative.h programs the hardware: UBWC 5.0, bank swizzle
            // levels 2 and 3 off. Until rc8 these were the X1's (levels on).
            r->highest_bank_bit=layout::highestBankBit;
            r->ubwc_swizzle=(layout::level2Off ? 0:2)|(layout::level3Off ? 0:4);
            r->macrotile_mode=1;r->ubwc_version=5;
            r->flags=NativeAdrenoDeviceClientIova;
            return native::Done;
        }
        case NativeAdrenoMethodBoAlloc: {
            const auto *q=input<NativeAdrenoAbiBoAlloc>(in,inBytes);
            auto *r=output<NativeAdrenoAbiBoAllocReply>(out,outBytes);
            if (!q || !r || !q->bytes || (q->bytes&4095)) return native::BadArgument;
            if (q->bytes>native::mostBytes) return refuse(native::TooBig,q->bytes,native::BadArgument);
            unsigned slot=0;
            while (slot<native::mostBuffers && buffers[slot].used) ++slot;
            if (slot==native::mostBuffers) return refuse(native::NoSlot,q->bytes,native::NoResources);
            void *memory=affords(q->bytes) ? backing.allocate(q->bytes):nullptr;
            if (!memory) return refuse(native::NoPages,q->bytes,native::NoMemory);
            buffers[slot]={memory,uint32_t(q->bytes),0,true,false,false,false,false,0,nullptr};
            ++live;
            wired+=q->bytes;
            if (peak<wired) peak=wired;
            holds();
            r->handle=slot+1;
            return native::Done;
        }
        case NativeAdrenoMethodBoImport: {
            // The caller's own pages (an IOSurface's), pinned where they are, as
            // upstream eaa3489 X1EAdrenoService.cpp takes them. Memory the caller
            // may only read is pinned for reading and never mapped for writing.
            const auto *q=input<NativeAdrenoAbiBoImport>(in,inBytes);
            auto *r=output<NativeAdrenoAbiBoAllocReply>(out,outBytes);
            const unsigned mode=borrowMode();
            if (!mode) return native::Unsupported;
            if (!q || !r || !q->address || (q->address&4095) || !q->bytes || (q->bytes&4095)) return native::BadArgument;
            if (q->bytes>native::mostBytes) return refuse(native::TooBig,q->bytes,native::BadArgument);
            if (borrowedBytes+q->bytes>native::mostBorrowed) return refuse(native::LentFull,q->bytes,native::NoResources);
            unsigned slot=0;
            while (slot<native::mostBuffers && buffers[slot].used) ++slot;
            if (slot==native::mostBuffers) return refuse(native::NoSlot,q->bytes,native::NoResources);
            bool readOnly=false;
            uint64_t begin=backing.now();
            void *memory=backing.borrow(q->address,q->bytes,&readOnly);
            slow(Stalls::Pin,begin,unsigned(q->bytes));
            if (!memory) return refuse(native::NotPinned,q->bytes,native::NoMemory);
            // Cleaning needs a place to reach the pages from; leaves through the caches do not.
            void *view=mode==1 ? backing.view(memory,readOnly):nullptr;
            if (mode==1 && !view) {backing.giveBack(memory,nullptr,readOnly);return refuse(native::NotPinned,q->bytes,native::NoMemory);}
            buffers[slot]={memory,uint32_t(q->bytes),0,true,false,false,true,readOnly,uint8_t(mode),view};
            ++live;++lent;
            borrowedBytes+=q->bytes;
            holds();
            if (bridge->trace.data && !app) ++bridge->trace.data->native.v[NativeStats::Borrowed];
            r->handle=slot+1;
            return native::Done;
        }
        case NativeAdrenoMethodBoMap: {
            const auto *q=input<NativeAdrenoAbiBoMap>(in,inBytes);
            auto *r=output<NativeAdrenoAbiBoMapReply>(out,outBytes);
            auto *b=q ? find(q->handle):nullptr;
            if (!r || !b || b->iova || !(q->permissions&1) || (q->permissions&~3u)) return native::BadArgument;
            uint64_t begin=backing.now();
            Lease lease(bridge,12);
            if (!lease.held) return native::Busy;
            slow(Stalls::Door,begin,b->bytes);
            const auto *g=gate();
            if (!g) return native::NotReady;
            // The first mapping of a service opens the window.
            if (const unsigned code=g->open(bridge->context)) return result(code);
            Pages pages{this,b};
            const bool write=(q->permissions&2) && !b->readOnly;
            // Borrowed pages go through the CPU's caches only where the tool chose that when they were taken.
            const unsigned access=(write ? 1u:0u)|(b->borrowed && b->how==2 ? 2u:0u);
            if (const unsigned code=mapped(g,q->iova,b->bytes,access,&pages))
                return refuse(native::NotMapped,b->bytes,result(code));
            slow(Stalls::Map,begin,b->bytes);
            b->iova=q->iova;
            b->write=write;
            r->iova=q->iova;
            return native::Done;
        }
        case NativeAdrenoMethodBoFree: {
            const auto *q=input<NativeAdrenoAbiBoFree>(in,inBytes);
            auto *b=q ? find(q->handle):nullptr;
            if (!b) return native::BadArgument;
            drop(*b);
            return native::Done;
        }
        case NativeAdrenoMethodBoCpuMap: {
            const auto *q=input<NativeAdrenoAbiBoCpuMap>(in,inBytes);
            auto *r=output<NativeAdrenoAbiBoCpuMapReply>(out,outBytes);
            auto *b=q ? find(q->handle):nullptr;
            // Borrowed pages are the caller's already: there is nothing to map for it.
            if (!r || !b || b->borrowed) return native::BadArgument;
            r->token=uint32_t(q->handle);
            r->bytes=b->bytes;
            return native::Done;
        }
        case NativeAdrenoMethodBoCpuUnmap: {
            const auto *q=input<NativeAdrenoAbiBoCpuUnmap>(in,inBytes);
            return q && find(q->handle) && q->token==q->handle ? native::Done:native::BadArgument;
        }
        case NativeAdrenoMethodSubmit: {
            // The record is as long as its count says, not the whole array.
            struct Head {uint32_t count,reserved;uint64_t queue,waitFence,waitTimeout;};
            const auto *h=input<Head>(in,inBytes);
            auto *r=output<NativeAdrenoAbiSubmitReply>(out,outBytes);
            if (!h || !r || !h->count || h->count>native::mostCalls || h->reserved>1 || h->queue ||
                inBytes<sizeof(Head)+sizeof(NativeAdrenoAbiSubmitBuffer)*h->count) return native::BadArgument;
            const auto *e=reinterpret_cast<const NativeAdrenoAbiSubmitBuffer *>(h+1);
            NativeCall *calls=scratch;
            for (unsigned i=0;i<h->count;i++) {
                const auto *b=find(e[i].handle);
                if (!b || !b->iova || !e[i].bytes || (e[i].bytes&3) || e[i].bytes/4>native::mostWords ||
                    e[i].iova<b->iova || e[i].iova-b->iova>=b->bytes || e[i].bytes>b->bytes-(e[i].iova-b->iova))
                    return native::BadArgument;
                calls[i]={e[i].iova,uint32_t(e[i].bytes/4)};
            }
            if (app) return submitApp(calls,h->count,r);
            // rc22, in patches/0002: the driver submits from a thread of its own, so
            // that a frame may reach the display before its commands reach here.
            if (h->reserved && bridge->trace.data) {
                __atomic_store_n(&bridge->trace.data->view.lag,1u,__ATOMIC_RELEASE);
                bridge->count(NativeStats::Lagged);
            }
            const uint64_t entered=backing.now();
            if (auto *d=bridge->trace.data) {
                const unsigned at=unsigned(entered/1000),waited=__atomic_exchange_n(&d->view.waited,0u,__ATOMIC_ACQ_REL);
                const unsigned gap=at-d->view.lastCall;
                // Not the pauses of a desktop at rest.
                if (d->view.lastCall && gap<200000) {
                    const unsigned own=gap>waited ? gap-waited:0;
                    bridge->count(NativeStats::GapUs,own);
                    bridge->waited(Stalls::Client,at-own,at);
                }
                // A frame that waits for a scan buffer enters the ring first: see NativeView.
                unsigned i=0;
                for (;i<200 && __atomic_load_n(&d->view.next.memory,__ATOMIC_ACQUIRE) && alive();i++) {
                    if (!i) bridge->count(NativeStats::Held);
                    backing.nap(500);
                }
                if (i) bridge->waited(Stalls::Hold,at,unsigned(backing.now()/1000),NativeStats::HeldUs,NativeStats::HeldMost);
            }
            // rc14: what the CPU wrote into borrowed pages reaches memory before
            // the GPU reads it, and no line of the CPU's outlives what the GPU writes.
            syncBorrowed(false);
            unsigned done=0,code=0;
            {
                Lease lease(bridge);
                if (!lease.held) return native::Busy;
                const auto *g=gate();
                if (!g) return native::NotReady;
                code=g->submit(bridge->context,calls,h->count,&done);
            }
            if (auto *d=bridge->trace.data) {
                const uint64_t left=backing.now();
                bridge->count(NativeStats::SubmitUs,unsigned((left-entered)/1000));
                d->view.lastCall=unsigned(left/1000);
            }
            if (done) __atomic_store_n(&fence,done,__ATOMIC_RELEASE);
            if (code) return result(code);
            if (cleans()) {
                // The kernel cleans the caches after the GPU has written.
                const NativeAdrenoAbiWaitFence all{done,100000000ull};
                int ended=native::Timeout;
                for (unsigned i=0;i<100 && ended==native::Timeout;i++) ended=waitFence(&all);
                if (ended) return ended;
            }
            syncBorrowed(true);
            r->fence=done;
            return native::Done;
        }
        case NativeAdrenoMethodWaitFence: {
            return waitFence(input<NativeAdrenoAbiWaitFence>(in,inBytes));
        }
        case NativeAdrenoMethodGetTimestamp: {
            auto *r=output<NativeAdrenoAbiTimestamp>(out,outBytes);
            if (!r) return native::BadArgument;
            r->ticks=backing.now();
            return native::Done;
        }
        case NativeAdrenoMethodGetStatus: {
            auto *r=output<NativeAdrenoAbiStatus>(out,outBytes);
            if (!r) return native::BadArgument;
            // A service that has failed closes a moment later: say so at once.
            const unsigned state=Broker::read(bridge->state);
            r->faults=(state==Broker::Open || state==Broker::Leased) && !Broker::read(bridge->p.error) ? 0:1;
            return native::Done;
        }
        case NativeAdrenoMethodCreateQueue: {
            auto *r=output<NativeAdrenoAbiQueueReply>(out,outBytes);
            if (!r) return native::BadArgument;
            r->queue=1;
            return native::Done;
        }
        case native::StageMethod: {
            // rc7, for the test tool: {1, stage} takes one stage of the opening,
            // {2, parts} chooses the parts of the frames that follow. rc14:
            // {3, mode} chooses how borrowed pages are offered, while none is lent.
            struct Request {uint32_t what,value;};
            const auto *q=input<Request>(in,inBytes);
            // rc16, {4}: is the GPU service up? Done if it is, NotReady while
            // nobody has begun to start it (the caller may wait), IOError once it has
            // failed or closed. Asked by the plug-in in WindowServer, which
            // starts earlier than the service does (SurfaceRoute.h).
            if (q && q->what==4) {
                if (bridge->trace.data) __atomic_add_fetch(&bridge->trace.data->native.v[NativeStats::Asks],1u,__ATOMIC_RELAXED);
                // 27.3-0.0.16: on the other route this service never opens, and the caller is not to wait for it.
                if (Broker::read(bridge->otherRoute)) return native::IOError;
                const unsigned state=Broker::read(bridge->state);
                // rc18: Busy while the worker is powering the GPU up (it has not
                // opened the service yet, and will open it or fail).
                if (state==Broker::Cold)
                    return bridge->trace.data && Broker::read(bridge->trace.data->native.v[NativeStats::Starting]) ? native::Busy:native::NotReady;
                return (state==Broker::Open || state==Broker::Leased) && !Broker::read(bridge->p.error) ? native::Done:native::IOError;
            }
            // rc23: how the GPU is opened and what a frame has are not an application's to choose.
            if (app) return native::Unsupported;
            if (q && q->what==3) {
                if (q->value>3 || lent || !bridge->trace.data) return native::BadArgument;
                __atomic_store_n(&bridge->trace.data->nativeBorrow,q->value,__ATOMIC_RELEASE);
                return native::Done;
            }
            if (!q || (q->what!=1 && q->what!=2)) return native::BadArgument;
            Lease lease(bridge);
            if (!lease.held) return native::Busy;
            const auto *g=gate();
            if (!g) return native::NotReady;
            return result(q->what==1 ? g->stage(bridge->context,q->value):g->parts(bridge->context,q->value));
        }
        case NativeAdrenoMethodCloseQueue:
        case NativeAdrenoMethodSetPriority:
        case NativeAdrenoMethodNote:
        case NativeAdrenoMethodSetMetadata:
            return native::Done;
        }
        return native::Unsupported;
    }
    // The tunnel of the interface: {'NTNL', method, record} through any selector.
    int tunnel(const void *in,size_t inBytes,void *out,size_t *outBytes) {
        const auto *h=static_cast<const uint32_t *>(in);
        if (!in || inBytes<8 || h[0]!=0x4e544e4cu) return native::BadArgument;
        if (h[1]==0xffffffffu) {
            if (outBytes) *outBytes=0;
            return native::Done;
        }
        size_t none=0;
        return call(h[1],inBytes>8 ? h+2:nullptr,inBytes-8,out,outBytes ? outBytes:&none);
    }
};
static_assert(native::windowStart==0x40100000 && native::windowBytes==0xfff00000 && native::mostCalls==128);
} // namespace m7
