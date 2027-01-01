// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Host doubles for descriptor lifetime and selector tests. These do not
// emulate IOKit service matching, authentication or the macOS sandbox.
#pragma once
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

namespace fixture {
// Memory of a calling process, by address. Fixed physical pages in the order
// of their first use, so neighbours are not contiguous for the GPU either.
struct Caller {
    static constexpr uint64_t base=0x400000000ull;
    struct Range {unsigned char *data;size_t size;bool writable;};
    std::vector<Range> ranges;
    std::map<uintptr_t,unsigned> frames;
    std::vector<uintptr_t> order;
    int live=0,wired=0,mapped=0,refuse=0;       // REFUSE: that many prepares from now on fail
    unsigned taken=0;
    Range *find(uint64_t p,size_t n) {
        for (auto &r:ranges) if (p>=uintptr_t(r.data) && n<=r.size && p-uintptr_t(r.data)<=r.size-n) return &r;
        return nullptr;
    }
    uint64_t physical(uintptr_t p) {
        auto page=p&~uintptr_t(4095);
        auto it=frames.find(page);
        if (it==frames.end()) {it=frames.emplace(page,unsigned(order.size())).first;order.push_back(page);}
        return base+uint64_t(it->second^1u)*4096+(p&4095);
    }
    void *host(uint64_t pa) {
        const unsigned n=unsigned((pa-base)/4096)^1u;
        assert(pa>=base && n<order.size());
        return reinterpret_cast<void *>(order[n]+(pa&4095));
    }
};
static Caller caller;
enum { kIODirectionOut=2, kIODirectionInOut=3 };
using IOByteCount=uint64_t;
static constexpr void *kIOMemoryMapperNone=nullptr;
inline int current_task() {return 1;}
static constexpr int kernel_task=0,kIOMapAnywhere=1;
struct IOMemoryMap {
    unsigned char *data;
    uint64_t getVirtualAddress() const {return uintptr_t(data);}
    void release() {--caller.mapped;delete this;}
};
struct Descriptor {
    std::vector<unsigned> words;
    unsigned char *bytes=nullptr;      // of the caller, instead of WORDS
    size_t size=0;
    int refs=1,wires=0;
    bool writes=false;
    static Descriptor *withAddressRange(uint64_t p,uint64_t n,int direction,int) {
        assert(!(p&4095) && n && !(n&4095));
        auto *d=new Descriptor(0);
        d->bytes=reinterpret_cast<unsigned char *>(p);d->size=n;d->writes=direction==kIODirectionInOut;
        ++caller.live;++caller.taken;
        return d;
    }
    IOMemoryMap *createMappingInTask(int,uint64_t,int) {
        assert(bytes && wires && writes);++caller.mapped;
        return new IOMemoryMap{bytes};
    }
    void retain() {++refs;}
    void release() {
        assert(bytes && refs>0);
        if (--refs) return;
        assert(!wires);--caller.live;delete this;
    }
    uint64_t getPhysicalSegment(uint64_t off,IOByteCount *n,void *) {
        assert(bytes && wires && off<size && !(off&4095));
        *n=4096;
        return caller.physical(uintptr_t(bytes)+off);
    }
    bool prepared=false,failPrepare=false,shortRead=false,shortWrite=false;
    explicit Descriptor(unsigned n):words(n/4) {}
    size_t getLength() const {return bytes ? size:words.size()*4;}
    int prepare() {
        if (bytes) {
            auto *r=caller.find(uintptr_t(bytes),size);
            if (!r || (writes && !r->writable) || (caller.refuse && !--caller.refuse)) return -1;
            ++wires;++caller.wired;return 0;
        }
        assert(!prepared); if (failPrepare) return -1; prepared=true;return 0;}
    void complete() {
        if (bytes) {assert(wires>0);--wires;--caller.wired;return;}
        assert(prepared);prepared=false;}
    size_t readBytes(uint64_t off,void *to,size_t n) {
        if (bytes) {assert(wires && off<=size && n<=size-off);memcpy(to,bytes+off,n);return n;}
        assert(prepared && off<=getLength() && n<=getLength()-off);
        memcpy(to,reinterpret_cast<unsigned char *>(words.data())+off,n);
        return shortRead ? 0:n;
    }
    size_t writeBytes(uint64_t off,const void *from,size_t n) {
        if (bytes) {assert(wires && writes && off<=size && n<=size-off);memcpy(bytes+off,from,n);return n;}
        assert(prepared && off<=getLength() && n<=getLength()-off);
        memcpy(reinterpret_cast<unsigned char *>(words.data())+off,from,n);
        return shortWrite ? 0:n;
    }
};
struct IOExternalMethodArguments {
    unsigned asyncWakePort=0,structureInputSize=0,structureOutputSize=0,structureOutputDescriptorSize=0;
    void *structureVariableOutputData=nullptr;
    Descriptor *structureInputDescriptor=nullptr,*structureOutputDescriptor=nullptr;
    unsigned scalarInputCount=0,scalarOutputCount=0;
    uint64_t *scalarInput=nullptr,*scalarOutput=nullptr;
};
// The kernel heap. REFUSE: that many allocations from now on fail.
struct Heap {int live=0,refuse=0;unsigned taken=0;};
static Heap heap;
inline void *IOMallocZero(size_t n) {
    if (heap.refuse && !--heap.refuse) return nullptr;
    ++heap.live;++heap.taken;
    return calloc(1,n);
}
inline void IOFree(void *p,size_t) {assert(p && heap.live>0);--heap.live;free(p);}
using IOReturn=int;
enum { kIOReturnSuccess=0, kIOReturnBadArgument=1, kIOReturnNoMemory=2,
       kIOReturnNotReady=3, kIOReturnIOError=4, kIOReturnBusy=5, kIOReturnUnsupported=6, kIOReturnNotPermitted=7 };
using IOMemoryDescriptor=Descriptor;
struct OSObject {};
struct IOExternalMethodDispatch {};
struct IOService {
    bool inactive=false;
    bool isInactive() const {return inactive;}
    unsigned refs=1;
    void release() {assert(refs);--refs;}
};
struct IOUserClient:IOService {
    void terminate() {inactive=true;}
    virtual void free() {}
    virtual IOReturn clientClose()=0;
    virtual IOReturn externalMethod(uint32_t,IOExternalMethodArguments *,IOExternalMethodDispatch *,
                                    OSObject *,void *)=0;
};
static const char *name="WindowServer";
inline void proc_selfname(char *buf,size_t cap) {assert(strlen(name)<cap);strcpy(buf,name);}
#define M7_HOST_CLIENT
#define OSDeclareDefaultStructors(cls)
#define OSDefineMetaClassAndStructors(cls,base)
#define OSSafeReleaseNULL(p) do { if (p) p->release(); p=nullptr; } while(0)
#include "../../drivers/gpu/MetalClient.h"
#undef OSSafeReleaseNULL
#undef OSDefineMetaClassAndStructors
#undef OSDeclareDefaultStructors
#undef M7_HOST_CLIENT

struct Connection {
    IOService owner;
    SurfaceMetalClient client;
    explicit Connection(m7::Broker &b,bool ws=true) {
        name=ws ? "WindowServer":"App";
        client.connect(b,&owner);
        client.attached();
    }
    ~Connection() {
        assert(!client.clientClose() && !client.clientClose());
        client.free();
        assert(!owner.refs);
    }
    int call(unsigned op,IOExternalMethodArguments &a) {
        return client.externalMethod(op,&a,nullptr,nullptr,nullptr);
    }
    uint64_t query() {
        uint64_t state=99;
        IOExternalMethodArguments a{};
        a.scalarOutputCount=1;a.scalarOutput=&state;
        assert(!call(0,a));return state;
    }
    int ack(uint64_t value,unsigned op=3) {
        IOExternalMethodArguments a{};
        a.scalarInputCount=1;a.scalarInput=&value;
        return call(op,a);
    }
    int fill(uint64_t value,Descriptor &dst,unsigned op=5) {
        IOExternalMethodArguments a{};
        a.scalarInput=&value;a.scalarInputCount=1;
        a.structureOutputDescriptor=&dst;
        auto rc=call(op,a);
        assert(!dst.prepared);
        if (!rc) assert(a.structureOutputDescriptorSize==dst.getLength());
        return rc;
    }
    int transfer(unsigned op,Descriptor &src,Descriptor &dst) {
        IOExternalMethodArguments a{};
        a.structureInputDescriptor=&src;
        a.structureOutputDescriptor=&dst;
        a.structureOutputDescriptorSize=unsigned(dst.getLength());
        auto rc=call(op,a);
        assert(!src.prepared && !dst.prepared);
        if (!rc) assert(a.structureOutputDescriptorSize==src.getLength());
        return rc;
    }
};
inline void checkUpload(m7::Broker &b) {
    Connection c(b);
    assert(!b.wsHello && c.query()==1 && c.query()==1 && b.wsHello==1);
    Descriptor src(16384),dst(16384);
    for (unsigned j=0;j<4096;j++) src.words[j]=0xff000000u|(j*0x010713u & 0xffffff);
    assert(!c.transfer(2,src,dst) && src.words==dst.words && !c.ack(1));
    assert(b.returned==1 && b.wsDelivered==1 && b.delivered==1);
}
} // namespace fixture
