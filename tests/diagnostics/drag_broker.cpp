// SPDX-License-Identifier: MIT
// rc24. The kernel's side of tests/drag_open.m: the client and the broker of
// the driver, opened the way the native route opens them (reading only), and
// a display that flips sixty times a second.
#include "../../drivers/gpu/MetalBridge.h"
#include "../gpu/client_mock.h"
#include <chrono>
#include <thread>

using namespace m7;
using namespace fixture;
namespace {
Broker broker;
PresentationLog::Data data;
IOService panel;
struct Reader:SurfaceMetalClient {
    Reader() {connect(broker,&panel,true);attached();}
};
Reader *reader;
}
extern "C" int drag_connect() {
    if (reader) return 1;
    fixture::name="SurfaceDrag";
    broker.trace.data=&data;
    broker.trace.stamp=[] {return unsigned(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1000);};
    broker.route();
    Broker::store(data.nativeRoute,1);
    Broker::store(broker.state,Broker::Open);
    reader=new Reader;
    std::thread([] {
        for (;;) {
            std::this_thread::sleep_for(std::chrono::microseconds(16667));
            broker.trace.start=broker.trace.stamp()-9000;
            broker.trace.route=64;broker.trace.epoch=1;++broker.trace.shaders;
            broker.trace.latch(broker.trace.stamp());
        }
    }).detach();
    return 0;
}
extern "C" int drag_call(unsigned selector,const uint64_t *in,unsigned count,uint64_t *out,unsigned *room) {
    IOExternalMethodArguments a{};
    a.scalarInput=const_cast<uint64_t *>(in);a.scalarInputCount=count;
    a.scalarOutput=out;a.scalarOutputCount=room ? *room:0;
    return reader->externalMethod(selector,&a,nullptr,nullptr,nullptr);
}
// Everything else of the interface is refused beside the native route.
extern "C" unsigned drag_refused() {
    unsigned n=0;
    for (unsigned selector=1;selector<64;selector++) {
        uint64_t in[16]={1},out[16]={};
        unsigned room=1;
        n+=selector!=33 && selector!=34 && selector!=35 && drag_call(selector,in,1,out,&room)==kIOReturnNotPermitted;
    }
    return n;
}
