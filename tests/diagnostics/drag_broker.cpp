// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc24. The kernel's side of tests/diagnostics/drag_open.m: the client and the Broker of the driver, and a display that flips sixty
// times a second.
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <thread>

// IOKit as far as the client needs it.
using IOReturn=int;
enum {kIOReturnSuccess=0,kIOReturnBadArgument=1,kIOReturnNotReady=3,kIOReturnUnsupported=6};
struct IOExternalMethodArguments {
    unsigned asyncWakePort=0,structureInputSize=0,structureOutputSize=0;
    void *structureVariableOutputData=nullptr,*structureInputDescriptor=nullptr,*structureOutputDescriptor=nullptr;
    unsigned scalarInputCount=0,scalarOutputCount=0;
    uint64_t *scalarInput=nullptr,*scalarOutput=nullptr;
};
struct OSObject {};
struct IOExternalMethodDispatch {};
struct IOUserClient {
    bool ended=false;
    bool isInactive() const {return ended;}
    void terminate() {assert(!ended);ended=true;}
    virtual IOReturn clientClose()=0;
    virtual IOReturn externalMethod(uint32_t,IOExternalMethodArguments *,IOExternalMethodDispatch *,OSObject *,void *)=0;
};
#define M7_HOST_CLIENT
#define OSDeclareDefaultStructors(cls)
#define OSDefineMetaClassAndStructors(cls,base)
#include "../../drivers/gpu/FrameClient.h"

using namespace m7;
namespace {
Broker broker;
PresentationLog::Data data;
SurfaceFrameClient *reader;
}
extern "C" int drag_call(unsigned selector,const uint64_t *in,unsigned count,uint64_t *out,unsigned *room) {
    IOExternalMethodArguments a{};
    a.scalarInput=const_cast<uint64_t *>(in);a.scalarInputCount=count;
    a.scalarOutput=out;a.scalarOutputCount=room ? *room:0;
    return reader->externalMethod(selector,&a,nullptr,nullptr,nullptr);
}
extern "C" int drag_connect() {
    if (reader) return 1;
    reader=new SurfaceFrameClient;
    uint64_t state=9,row[5]={},zero=0;
    unsigned one=1,five=5;
    // Before there is a Broker, and before the display's pictures are the GPU's.
    assert(drag_call(0,nullptr,0,&state,&one)==kIOReturnBadArgument);
    reader->connect(broker);
    assert(!drag_call(0,nullptr,0,&state,&one) && !state && drag_call(33,&zero,1,row,&five)==kIOReturnNotReady);
    broker.trace.data=&data;
    broker.trace.stamp=[] {return unsigned(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1000);};
    Broker::store(broker.state,Broker::Open);
    // Only what the program asks, in its shape.
    uint64_t far=1ull<<32;
    unsigned four=4;
    assert(drag_call(33,&far,1,row,&five)==kIOReturnBadArgument && drag_call(33,&zero,1,row,&four)==kIOReturnBadArgument &&
           drag_call(33,nullptr,0,row,&five)==kIOReturnBadArgument && drag_call(0,&zero,1,&state,&one)==kIOReturnBadArgument);
    std::thread([] {
        for (;;) {
            std::this_thread::sleep_for(std::chrono::microseconds(16667));
            broker.trace.start=broker.trace.stamp()-9000;
            ++broker.trace.jobs;
            broker.trace.latch(broker.trace.stamp());
        }
    }).detach();
    return 0;
}
// Everything else of the interface is refused.
extern "C" unsigned drag_refused() {
    unsigned n=0;
    for (unsigned selector=1;selector<64;selector++) {
        uint64_t in[16]={1},out[16]={};
        unsigned room=1;
        n+=selector!=33 && drag_call(selector,in,1,out,&room)==kIOReturnUnsupported;
    }
    return n;
}
