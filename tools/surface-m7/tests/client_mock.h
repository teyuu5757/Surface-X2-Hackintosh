// SPDX-License-Identifier: MIT
// Host doubles for descriptor lifetime and selector tests. These do not
// emulate IOKit service matching, authentication or the macOS sandbox.
#pragma once
#include <cassert>
#include <cstring>
#include <vector>

namespace fixture {
struct Descriptor {
    std::vector<unsigned> words;
    bool prepared=false,failPrepare=false,shortRead=false,shortWrite=false;
    explicit Descriptor(unsigned n):words(n/4) {}
    size_t getLength() const {return words.size()*4;}
    int prepare() {assert(!prepared); if (failPrepare) return -1; prepared=true;return 0;}
    void complete() {assert(prepared);prepared=false;}
    size_t readBytes(unsigned off,void *to,size_t n) {
        assert(prepared && off<=getLength() && n<=getLength()-off);
        memcpy(to,reinterpret_cast<unsigned char *>(words.data())+off,n);
        return shortRead ? 0:n;
    }
    size_t writeBytes(unsigned off,void *from,size_t n) {
        assert(prepared && !off && n==getLength());
        memcpy(words.data(),from,n);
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
using IOReturn=int;
enum { kIOReturnSuccess=0, kIOReturnBadArgument=1, kIOReturnNoMemory=2,
       kIOReturnNotReady=3, kIOReturnIOError=4, kIOReturnBusy=5 };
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
#include "../MetalClient.h"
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
