// SPDX-License-Identifier: MIT
// Stage 1 of the native route: the kernel side of the interface that Mesa's
// Adreno driver speaks on Darwin. NativeAdrenoABI.h beside this file is an
// unchanged copy of upstream eaa3489 tools/stage1-kc/native-gpu (MIT): the
// Surface's kernel sources are built from this folder alone, and
// tests/test_pm4.py holds the two files equal. Only what a single client needs to draw
// off screen: buffers of its own, mapped where it asks inside the window of
// GpuNative.h, and command buffers that complete before the call returns.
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
             Refused=int(0xe00002e2) };
constexpr unsigned chip=0x44070031;         // Mesa's id of the Adreno X2-85
// The client's part of the window of GpuNative.h (3 GiB since rc19; this file is also built without that one,
// and native/kmd_host.cpp holds the two together).
constexpr unsigned windowStart=0x40100000, windowBytes=0xbff00000;
constexpr uint64_t mostBytes=256ull<<20;    // one buffer (64 MiB until rc18)
constexpr unsigned mostBuffers=2048, mostCalls=128, mostWords=0xfffff;
constexpr unsigned StageMethod=0x1001;     // rc7: beside the methods of NativeAdrenoABI.h, for the test tool
// rc14: pages a client lends (BoImport), at most this much at a time.
constexpr uint64_t mostBorrowed=1536ull<<20;   // 768 MiB until rc18, of a window of 1 GiB
// rc19: why a request for memory was refused (NativeStats::RefusedWhy).
enum : unsigned { TooBig=1, NoSlot=2, NoPages=4, LentFull=8, NotPinned=16, NotMapped=32 };
}

template<class Backing> struct NativeService {
    struct Buffer {
        void *memory;
        uint32_t bytes, iova;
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
    uint64_t wired=0, peak=0, borrowedBytes=0;
    unsigned counts[24]{};

    const NativeGate *gate() const {return bridge && bridge->trace.data ? bridge->trace.data->gate:nullptr;}
    // rc19: a request for memory that is refused is counted with its reason
    // and size, and what the client holds is kept for the journal.
    int refuse(unsigned why,uint64_t bytes,int code) {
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
        auto &v=bridge->trace.data->native.v;
        v[NativeStats::Live]=live;
        v[NativeStats::OwnMiB]=unsigned(wired>>20);
        v[NativeStats::LentMiB]=unsigned(borrowedBytes>>20);
    }
    // The lease of the display's GPU service, for at most 16 ms of waiting.
    struct Lease {
        Broker *b;
        bool held;
        explicit Lease(Broker *broker) : b(broker), held(broker && broker->enter(16000,broker->queued)) {}
        ~Lease() {if (held) b->release();}
        Lease(const Lease &)=delete;
        Lease &operator=(const Lease &)=delete;
    };
    Buffer *find(uint64_t handle) {
        if (!buffers || !handle || handle>native::mostBuffers) return nullptr;
        auto *b=buffers+(handle-1);
        return b->used && !b->lost ? b:nullptr;
    }
    struct Pages {
        NativeService *self;
        Buffer *buffer;
        static uint64_t at(void *who,unsigned offset) {
            auto *p=static_cast<Pages *>(who);
            return offset<p->buffer->bytes ? p->self->backing.phys(p->buffer->memory,offset):0;
        }
    };
    static int result(unsigned gateCode) {
        return gateCode==0 ? native::Done:gateCode==1 ? native::BadArgument:gateCode==2 ? native::NotReady:native::IOError;
    }
    // A buffer leaves the window before its pages go back. If that cannot be
    // shown, the pages stay wired for good: the GPU may still reach them.
    void drop(Buffer &b) {
        bool gone=!b.iova;
        if (!gone) {
            Lease lease(bridge);
            const auto *g=gate();
            gone=lease.held && g && g->unmap(bridge->context,b.iova,b.bytes)==0;
        }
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
    void close() {
        if (!buffers) return;
        for (unsigned i=0;i<native::mostBuffers;i++) if (buffers[i].used && !buffers[i].lost) drop(buffers[i]);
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
        if (bridge->trace.data) bridge->trace.data->native.v[NativeStats::Syncs]+=ranges;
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
            r->va_start=native::windowStart;
            r->va_size=native::windowBytes;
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
            void *memory=backing.allocate(q->bytes);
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
            void *memory=backing.borrow(q->address,q->bytes,&readOnly);
            if (!memory) return refuse(native::NotPinned,q->bytes,native::NoMemory);
            // Cleaning needs a place to reach the pages from; leaves through the caches do not.
            void *view=mode==1 ? backing.view(memory,readOnly):nullptr;
            if (mode==1 && !view) {backing.giveBack(memory,nullptr,readOnly);return refuse(native::NotPinned,q->bytes,native::NoMemory);}
            buffers[slot]={memory,uint32_t(q->bytes),0,true,false,false,true,readOnly,uint8_t(mode),view};
            ++live;++lent;
            borrowedBytes+=q->bytes;
            holds();
            if (bridge->trace.data) ++bridge->trace.data->native.v[NativeStats::Borrowed];
            r->handle=slot+1;
            return native::Done;
        }
        case NativeAdrenoMethodBoMap: {
            const auto *q=input<NativeAdrenoAbiBoMap>(in,inBytes);
            auto *r=output<NativeAdrenoAbiBoMapReply>(out,outBytes);
            auto *b=q ? find(q->handle):nullptr;
            if (!r || !b || b->iova || !(q->permissions&1) || (q->permissions&~3u) || q->iova>>32) return native::BadArgument;
            Lease lease(bridge);
            if (!lease.held) return native::Busy;
            const auto *g=gate();
            if (!g) return native::NotReady;
            // The first mapping of a service opens the window.
            if (const unsigned code=g->open(bridge->context)) return result(code);
            Pages pages{this,b};
            const bool write=(q->permissions&2) && !b->readOnly;
            // Borrowed pages go through the CPU's caches only where the tool chose that when they were taken.
            const unsigned access=(write ? 1u:0u)|(b->borrowed && b->how==2 ? 2u:0u);
            if (const unsigned code=g->map(bridge->context,uint32_t(q->iova),b->bytes,access,&Pages::at,&pages))
                return refuse(native::NotMapped,b->bytes,result(code));
            b->iova=uint32_t(q->iova);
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
            if (!h || !r || !h->count || h->count>native::mostCalls || h->reserved || h->queue ||
                inBytes<sizeof(Head)+sizeof(NativeAdrenoAbiSubmitBuffer)*h->count) return native::BadArgument;
            const auto *e=reinterpret_cast<const NativeAdrenoAbiSubmitBuffer *>(h+1);
            NativeCall *calls=scratch;
            for (unsigned i=0;i<h->count;i++) {
                const auto *b=find(e[i].handle);
                if (!b || !b->iova || !e[i].bytes || (e[i].bytes&3) || e[i].bytes/4>native::mostWords ||
                    e[i].iova<b->iova || e[i].iova-b->iova>=b->bytes || e[i].bytes>b->bytes-(e[i].iova-b->iova))
                    return native::BadArgument;
                calls[i]={uint32_t(e[i].iova),uint32_t(e[i].bytes/4)};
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
            syncBorrowed(true);
            if (code) return result(code);
            fence=done;
            r->fence=done;
            return native::Done;
        }
        case NativeAdrenoMethodWaitFence: {
            // Every fence this client was given has completed.
            const auto *q=input<NativeAdrenoAbiWaitFence>(in,inBytes);
            return q && q->fence<=fence ? native::Done:native::BadArgument;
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
                const unsigned state=Broker::read(bridge->state);
                // rc18: Busy while the worker is powering the GPU up (it has not
                // opened the service yet, and will open it or fail).
                if (state==Broker::Cold)
                    return bridge->trace.data && Broker::read(bridge->trace.data->native.v[NativeStats::Starting]) ? native::Busy:native::NotReady;
                return (state==Broker::Open || state==Broker::Leased) && !Broker::read(bridge->p.error) ? native::Done:native::IOError;
            }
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
static_assert(native::windowStart==0x40100000 && native::windowBytes==0xbff00000 && native::mostCalls==128);
} // namespace m7
