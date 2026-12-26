// SPDX-License-Identifier: MIT
#include "../MetalBridge.h"
#include "client_mock.h"
#include <algorithm>
#include <cstdio>

int main() {
    using namespace fixture;
    using namespace m7;
    for (auto s : {Broker::Open,Broker::Leased}) {
        assert(!Broker::serviceEnd(s,false,false));
        assert(Broker::serviceEnd(s,true,false)==Broker::Suspend);
        assert(Broker::serviceEnd(s,false,true)==Broker::Suspend);
    }
    assert(Broker::serviceEnd(Broker::Closed,false,false)==Broker::Budget);
    assert(Broker::serviceEnd(Broker::Failed,false,false)==Broker::Failure);
    unsigned horizon=100;
    for (unsigned i=1;i<60;i++) horizon+=Broker::sampleInterval(i);
    assert(horizon>50*3600 && maxTransfers>8192 && maxTransfers<65536);
    {
        std::vector<uint8_t> a(panelBytes+1),b(panelBytes);
        for (unsigned i=0;i<panelBytes;i++) a[i+1]=b[i]=uint8_t(i*7);
        assert(samePanel(a.data()+1,b.data()));
        for (unsigned i : {0u,7u,8u,63u,64u,127u,128u,4096u,panelBytes/2,panelBytes-1}) {
            b[i]^=1;
            assert(!samePanel(a.data()+1,b.data()));
            b[i]^=1;
        }
    }
    Broker b{};
    PresentationLog::Data traceData{};
    b.trace.data=&traceData;
    // Kernel construction alone conveys no evidence of a usable port.
    {
        Connection denied(b);
        assert(b.clients==1 && b.ws==1 && !b.wsHello && !b.polls);
    }
    assert(b.closeCount==1 && !b.wsHello);
    Connection ws(b),app(b,false);
    Descriptor src(16384),dst(16384),shortDst(8192),unaligned(18432);
    assert(ws.transfer(1,src,dst)==kIOReturnBadArgument && !b.received);
    assert(!ws.query() && !ws.query() && !app.query());
    assert(b.handshakes==2 && b.wsHello==1 && b.polls==3 && !b.livePolls);
    assert(ws.transfer(1,src,dst)==kIOReturnNotReady);
    assert(app.ack(1)==kIOReturnBadArgument && app.transfer(2,src,dst)==kIOReturnBadArgument);
    assert(ws.ack(1)==kIOReturnNotReady && b.returned==2);
    assert(ws.transfer(1,src,shortDst)==kIOReturnBadArgument);
    assert(ws.transfer(1,unaligned,unaligned)==kIOReturnBadArgument);
    assert(ws.transfer(99,src,dst)==kIOReturnBadArgument);
    src.failPrepare=true;
    assert(ws.transfer(1,src,dst)==kIOReturnNoMemory);
    src.failPrepare=false;dst.failPrepare=true;
    assert(ws.transfer(1,src,dst)==kIOReturnNoMemory);
    dst.failPrepare=false;
    std::vector<uint8_t> input(panelBytes),output(panelBytes);
    b.input=input.data();b.output=output.data();b.context=&b;
    b.run=[](void *v,Job,Shape shape) {
        auto &s=*static_cast<Broker *>(v);
        ++s.p.count;
        memcpy(s.output,s.input,shape.bytes());
        return true;
    };
    Broker::store(b.state,Broker::Open);
    uint64_t epoch=0;
    IOExternalMethodArguments status{};
    status.scalarOutputCount=1;status.scalarOutput=&epoch;
    assert(app.call(17,status)==kIOReturnBadArgument);
    assert(!ws.call(17,status) && epoch==1);
    assert(ws.query()==1 && b.claim());
    assert(!ws.call(17,status) && !epoch);
    assert(ws.transfer(2,src,dst)==kIOReturnBusy);
    b.release();
    assert(ws.transfer(2,src,dst)==kIOReturnBadArgument);
    assert(!b.p.count && !b.wsDelivered);
    src.shortRead=true;
    assert(ws.transfer(1,src,dst)==kIOReturnIOError && !b.p.count);
    src.shortRead=false;dst.shortWrite=true;
    assert(ws.transfer(1,src,dst)==kIOReturnIOError && !b.delivered);
    dst.shortWrite=false;
    assert(!app.transfer(1,src,dst) && b.delivered==1);
    b.now=[](void *) {return 42u;};
    assert(app.ack(18,14)==kIOReturnBadArgument && ws.ack(0,14)==kIOReturnBadArgument);
    assert(ws.ack(1ull<<32,14)==kIOReturnBadArgument);
    assert(!ws.ack(18,14) && !b.matchStore(19,43) && b.matchStore(18,45) && !b.matchStore(18,46));
    assert(!ws.ack(18,14) && !b.matchStore(18,2000042));
    assert(app.ack(42,18)==kIOReturnBadArgument && ws.ack(0,18)==kIOReturnBadArgument);
    assert(ws.ack(1ull<<32,18)==kIOReturnBadArgument && !b.p.indexAsked);
    assert(!ws.ack(42,18) && b.drawStore[2] && b.p.indexAsked==1);
    assert(!ws.ack(50,14) && !b.drawStore[2] && !b.matchStore(42,44));
    assert(b.matchStore(50,45) && !b.matchStore(50,46));
    uint64_t layout[]={55,3,6};
    IOExternalMethodArguments store{};
    store.scalarInput=layout;store.scalarInputCount=3;
    assert(app.call(19,store)==kIOReturnBadArgument);
    assert(!ws.call(19,store) && b.p.stores[2]==1 && b.storeKinds[7]==6 && b.drawStore[7]);
    layout[1]=8;
    assert(ws.call(19,store)==kIOReturnBadArgument);
    layout[1]=4;layout[2]=4;
    assert(ws.call(19,store)==kIOReturnBadArgument);
    layout[2]=0;
    assert(!ws.call(19,store) && !b.storeKinds[7] && !b.drawStore[7] && b.matchStore(55,46));
    uint64_t parts[10]={7,2,2,5,1};
    IOExternalMethodArguments stats16{};
    stats16.scalarInput=parts;stats16.scalarInputCount=10;
    assert(app.call(15,stats16)==kIOReturnBadArgument);
    assert(!ws.call(15,stats16) && b.wsStats[0]==7);
    assert(!ws.call(16,stats16) && b.wsDetail[0]==7 && b.wsStats[0]==7);
    assert(app.call(16,stats16)==kIOReturnBadArgument);
    parts[9]=65536;
    assert(ws.call(16,stats16)==kIOReturnBadArgument && b.wsDetail[0]==7);
    assert(ws.call(15,stats16)==kIOReturnBadArgument && b.wsStats[0]==7);
    assert(ws.ack(1)==kIOReturnNotReady);
    memset(b.input,0x77,24576);
    Descriptor partial(18432);
    assert(!ws.transfer(4,unaligned,partial) && b.p.copies==1 && b.input[18432]==0 && b.input[20480]==0x77);
    assert(app.fill(0x83,dst,8)==kIOReturnBadArgument);
    assert(ws.fill(0x42,dst,8)==kIOReturnBadArgument);
    assert(ws.transfer(9,src,dst)==kIOReturnBadArgument && !b.p.testCopies);
    assert(ws.ack(1,7)==kIOReturnNotReady && b.commandAck==2);
    unsigned long long invalid=256;
    assert(app.fill(invalid,dst)==kIOReturnBadArgument);
    IOExternalMethodArguments args{};
    uint64_t stats[]={1,2,3};
    args.scalarInput=stats;args.scalarInputCount=3;
    assert(!app.call(6,args) && b.legacyRender==1 && b.legacyCompute==2 && b.legacyBlit==3);
    assert(!traceData.legacyWS[0] && !ws.call(6,args) && traceData.legacyWS[0]==1 &&
           traceData.legacyWS[1]==2 && traceData.legacyWS[2]==3);
    {
        IOExternalMethodArguments req{};
        uint64_t seq=0,reply[5]{};
        req.scalarInput=&seq;req.scalarInputCount=1;
        req.scalarOutput=reply;req.scalarOutputCount=5;
        b.trace.data=nullptr;
        assert(app.call(33,req)==kIOReturnNotReady);
        b.trace.data=&traceData;
        assert(!app.call(33,req) && !reply[0]);
        // Only real in-flight main flips publish a receipt. Poll successes,
        // timeouts, cancellations and a second harvest cannot add frames.
        Broker sample{};
        sample.trace.latch(999);
        assert(!sample.trace.latest);
        PresentationLog::Data sampleData{};
        sample.trace.data=&sampleData;
        sample.trace.stamp=[](){return 11u;};
        sample.trace.start=0xfffffffdu;
        sample.trace.route=49;sample.trace.shaders=7;
        sample.dpu.enabled=2;
        assert(sample.advanceDisplay(false)==1 && !sample.trace.latest);
        sample.dpu.phase=Broker::InFlight;
        sample.dpu.retire=[](void *,bool){return 0;};
        assert(sample.advanceDisplay(false)==0 && !sample.trace.latest);
        sampleData.active.field[1]=250;
        sample.dpu.retire=[](void *,bool){return 1;};
        assert(sample.advanceDisplay(true)==1 && sample.trace.latest==1);
        assert(sample.advanceDisplay(true)==1 && sample.trace.latest==1);
        sample.dpu.phase=Broker::InFlight;
        sample.dpu.retire=[](void *,bool){return -1;};
        assert(sample.advanceDisplay(false)<0 && sample.trace.latest==1);
        sample.trace.sample(1,reply);
        assert(reply[1]==1 && unsigned(reply[2])-unsigned(reply[2]>>32)==14 &&
               reply[3]==(uint64_t(7)<<32|49));
        uint64_t cost[11]{};
        sample.trace.costs(1,cost);
        assert(cost[0]==1 && cost[1]==(uint64_t(250)<<32));
        uint64_t extended[14]={55,2,6,3,1};
        extended[13]=uint64_t(42)<<32;
        store.scalarInput=extended;store.scalarInputCount=14;
        assert(app.call(19,store)==kIOReturnBadArgument);
        extended[4]=2;
        assert(ws.call(19,store)==kIOReturnBadArgument);
        extended[4]=1;
        extended[6]=60000001;
        assert(ws.call(19,store)==kIOReturnBadArgument);
        extended[6]=0;
        assert(!ws.call(19,store) && traceData.pending[7].field[19]==42);
        b.noteStore(63,45);
        assert(!traceData.pending[7].field[19]);
        traceData.active.field[0]=1;
        for (unsigned i=0;i<=PresentationLog::capacity;i++) b.trace.latch(i);
        seq=1;
        assert(!app.call(33,req) && !reply[1] && !reply[2] && !reply[3]);
        assert(app.call(35,req)==kIOReturnBadArgument);
        req.scalarOutput=cost;req.scalarOutputCount=11;
        assert(!app.call(35,req) && !cost[0] && !cost[1]);
        seq=2;
        assert(!app.call(35,req) && cost[0]==2 && cost[1]==1);
        req.scalarOutput=reply;req.scalarOutputCount=5;
        assert(!app.call(33,req) && reply[1]==2 && reply[2]==1);
        seq=uint64_t(1)<<32;
        assert(app.call(33,req)==kIOReturnBadArgument);
        seq=0;req.scalarOutputCount=4;
        assert(app.call(33,req)==kIOReturnBadArgument);
    }
    stats[0]=65536;
    assert(app.call(6,args)==kIOReturnBadArgument);
    uint64_t air[16]{};
    args.scalarInput=air;args.scalarInputCount=16;
    for (unsigned i=0;i<32;i++) air[i/2]|=uint64_t(i+1)<<(32*(i%2));
    assert(ws.call(26,args)==kIOReturnBadArgument && !b.masksWS[0]);
    assert(!ws.call(22,args) && !app.call(22,args));
    assert(app.call(32,args)==kIOReturnBadArgument && !traceData.auditWS[0]);
    assert(!ws.call(32,args) && traceData.auditWS[0]==1 && traceData.auditWS[31]==32);
    {
        IOExternalMethodArguments sample{};
        uint64_t statsWS[16]{};
        sample.scalarOutput=statsWS;sample.scalarOutputCount=15;
        assert(app.call(34,sample)==kIOReturnBadArgument);
        sample.scalarOutputCount=16;
        assert(!app.call(34,sample) && statsWS[0]==(2ULL<<32|1));
        assert(statsWS[6]==(25ULL<<32|24) && statsWS[10]==32);
        b.trace.data=nullptr;
        assert(app.call(34,sample)==kIOReturnNotReady && ws.call(32,args)==kIOReturnNotReady);
        b.trace.data=&traceData;
    }
    air[15]|=1ull<<60;
    assert(ws.call(32,args)==kIOReturnBadArgument && traceData.auditWS[0]==1);
    air[15]&=~(1ull<<60);
    assert(!ws.call(31,args) && !app.call(31,args) && b.passWS[31]==32 && b.passApp[0]==1);
    assert(!ws.call(30,args) && !app.call(30,args) && b.whyWS[31]==32 && b.whyApp[0]==1);
    assert(!ws.call(29,args) && !app.call(29,args) && b.execWS[31]==32 && b.execApp[0]==1);
    assert(!ws.call(28,args) && !app.call(28,args) && b.outWS[31]==32 && b.outApp[0]==1);
    assert(!ws.call(27,args) && !app.call(27,args) && b.pathWS[31]==32 && b.pathApp[0]==1);
    assert(!ws.call(25,args) && !app.call(25,args) && b.diagWS[31]==32 && b.diagApp[0]==1);
    assert(!ws.call(24,args) && !app.call(24,args) && b.routeWS[30]==31 && b.routeApp[1]==2);
    for (unsigned i=0;i<32;i++) assert(b.frontWS[i]==i+1 && b.frontApp[i]==i+1);
    for (unsigned n:{8u,15u,17u,24u,32u}) {
        args.scalarInputCount=n;
        assert(ws.call(22,args)==kIOReturnBadArgument && ws.call(24,args)==kIOReturnBadArgument &&
               ws.call(25,args)==kIOReturnBadArgument && ws.call(27,args)==kIOReturnBadArgument &&
               ws.call(28,args)==kIOReturnBadArgument &&
               ws.call(29,args)==kIOReturnBadArgument &&
               ws.call(30,args)==kIOReturnBadArgument && ws.call(31,args)==kIOReturnBadArgument);
    }
    args.scalarInputCount=16;
    for (unsigned j:{0u,32u}) {
        air[15]=uint64_t(65536)<<j;
        assert(ws.call(31,args)==kIOReturnBadArgument && b.passWS[0]==1 && b.passWS[31]==32);
        assert(ws.call(30,args)==kIOReturnBadArgument && b.whyWS[0]==1 && b.whyWS[31]==32);
        assert(ws.call(29,args)==kIOReturnBadArgument && b.execWS[0]==1 && b.execWS[31]==32);
        assert(ws.call(28,args)==kIOReturnBadArgument && b.outWS[0]==1 && b.outWS[31]==32);
        assert(ws.call(27,args)==kIOReturnBadArgument && b.pathWS[0]==1 && b.pathWS[31]==32);
        assert(ws.call(25,args)==kIOReturnBadArgument && b.diagWS[0]==1 && b.diagWS[31]==32);
        assert(ws.call(22,args)==kIOReturnBadArgument && b.frontWS[0]==1 && b.frontWS[31]==32);
    }
    assert(ws.call(23,args)==kIOReturnBadArgument && !b.stagesWS[0]);
    for (unsigned i=0;i<16;i++) air[i]=i+1;
    air[8]=0x80000000u;
    assert(!ws.call(26,args) && !b.masksApp[8]);
    air[8]=9;
    assert(!ws.call(26,args) && b.masksWS[8]==0x80000009u && b.masksWS[0]==1);
    assert(!ws.call(23,args) && b.stagesWS[15]==16 && !b.stagesApp[15]);
    --args.scalarInputCount;
    assert(app.call(23,args)==kIOReturnBadArgument && app.call(26,args)==kIOReturnBadArgument);
    args.scalarInput=stats;args.scalarInputCount=3;
    IOExternalMethodArguments draw{};
    draw.structureOutputDescriptor=&dst;
    assert(ws.ack(1,13)==kIOReturnNotReady && b.drawAck==2);
    assert(app.call(12,draw)==kIOReturnBadArgument);
    assert(!ws.call(12,draw) && b.p.draw==1 && b.p.probeDraw==1);
    assert(!ws.ack(1,13) && b.drawAck==1);
    assert(!app.call(10,draw) && b.p.draw==2 && b.p.probeDraw==1);
    draw.structureOutputDescriptor=&unaligned;
    assert(app.call(10,draw)==kIOReturnBadArgument);
    assert(!app.fill(0xff830018u,dst,11) && b.p.clear==1 && dst.words[0]==0xff830018u);
    assert(app.fill(1ull<<32,dst,11)==kIOReturnBadArgument);
    assert(app.fill(0,dst,10)==kIOReturnBadArgument);
    assert(app.fill(0,unaligned,11)==kIOReturnBadArgument);
    draw.structureOutputDescriptor=&dst;
    assert(!ws.call(12,draw) && !ws.fill(0x83,dst,8));
    assert(b.detach() && ws.query()==2 && ws.transfer(1,src,dst)==kIOReturnNotReady);
    assert(!b.rearm());
    b.p.calibrated=1; b.suspended=1;
    assert(!b.rearm());
    b.suspended=0;b.p.error=1;
    assert(!b.rearm());
    b.p.error=0;
    assert(b.rearm() && b.round==1 && b.state==Broker::Cold && !b.p.count && !b.completed);
    assert(!b.rearm() && !b.claim() && !app.query());
    assert(ws.ack(1,13)==kIOReturnNotReady && ws.transfer(9,src,dst)==kIOReturnBadArgument);
    assert(!ws.call(17,status) && !epoch);
    b.context=&b;b.state=Broker::Open;b.input=input.data();b.output=output.data();
    b.run=[](void *v,Job job,Shape shape) {
        auto &s=*static_cast<Broker *>(v);
        if (job==BufferFill) memset(s.output,s.input[0],shape.bytes());
        else memcpy(s.output,s.input,shape.bytes());
        ++s.p.count;
        return true;
    };
    assert(ws.query()==1 && b.wsHello);
    uint64_t blit[]={1,1,3,3,0,2000};
    IOExternalMethodArguments report{};
    report.scalarInput=blit;report.scalarInputCount=6;
    assert(app.call(20,report)==kIOReturnBadArgument);
    assert(ws.call(20,report)==kIOReturnNotReady && !b.commandAck);
    blit[0]=2;
    assert(!ws.fill(0x83,src,8) && !ws.transfer(9,src,dst));
    assert(!ws.call(20,report) && !b.commandAck && b.p.probeAttempt==1);
    assert(ws.call(20,report)==kIOReturnNotReady);
    blit[1]=2;blit[3]=4;blit[5]=7;
    assert(!ws.fill(0x83,src,8) && !ws.transfer(9,src,dst));
    assert(!ws.call(20,report) && b.commandAck==1 && b.p.probeAttempt==2);
    assert(ws.call(20,report)==kIOReturnNotReady);
    puts("PASS plane metadata, stale epoch rejection, delayed blit completion and fresh retry");
    {
        Broker b;Connection c(b,false);
        unsigned u[1024]{};
        b.uniforms=u;b.context=&b;b.input=input.data();b.output=output.data();
        b.run=[](void *p,Job job,Shape s) {
            auto &b=*static_cast<Broker *>(p);
            assert(job==LayerDraw && s.bytes()==11520 && b.input[0]==0xc3 && b.output[0]==0x21);
            ++b.p.count;b.output[0]=0x54;return true;
        };
        Broker::store(b.state,Broker::Open);
        uint64_t info[]={1,1,1,0};
        Descriptor in(4096+4+11520),out(11520);
        IOExternalMethodArguments a{};
        a.scalarInputCount=4;a.scalarInput=info;a.structureInputDescriptor=&in;a.structureOutputDescriptor=&out;
        auto *v=in.words.data();
        v[22]=v[23]=v[24]=v[25]=layerFloat(1); v[1024]=0xc3;v[1025]=0x21;
        assert(c.call(21,a)==kIOReturnBadArgument && c.query()==1);
        for (unsigned i=1;i<=4096;i++) {
            unsigned x=layerFloat(i);float y=0;memcpy(&y,&x,4);assert(y==float(i));
        }
        for (unsigned k:{0,1,2,3}) {
            info[k]=~0ULL;assert(c.call(21,a)==kIOReturnBadArgument);info[k]=k<3;
        }
        for (unsigned k:{0,20,21,22,23,24,25,26,28,32,115}) {
            unsigned old=v[k];v[k]=0x7fc00000;
            assert(c.call(21,a)==kIOReturnBadArgument && !b.p.count);v[k]=old;
        }
        // Malformed r30 constants must never reach the command processor.
        for (unsigned k:{113,114}) {
            v[k]=layerFloat(1);
            assert(c.call(21,a)==kIOReturnBadArgument && !b.p.count);
            v[26]=layerFloat(1);v[k]=layerFloat(2);
            assert(c.call(21,a)==kIOReturnBadArgument && !b.p.count);
            v[26]=v[k]=0;
        }
        v[113]=layerFloat(1);v[26]=layerFloat(2);
        assert(c.call(21,a)==kIOReturnBadArgument && !b.p.count);
        v[113]=0;
        v[27]=layerFloat(2);v[26]=layerFloat(1);
        assert(c.call(21,a)==kIOReturnBadArgument && !b.p.count);
        info[3]=4; // descriptors still sized for four bytes
        assert(c.call(21,a)==kIOReturnBadArgument && !b.p.count);
        info[3]=0; v[26]=v[27]=0;
        v[25]=layerFloat(2);
        assert(c.call(21,a)==kIOReturnBadArgument && !b.p.count);
        v[25]=layerFloat(1);
        in.shortRead=true;
        assert(c.call(21,a)==kIOReturnBadArgument && !b.p.count && !in.prepared && !out.prepared);
        in.shortRead=false;
        out.shortWrite=true;
        assert(c.call(21,a)==kIOReturnIOError && b.p.layerIssued==1 && !b.p.layerApp);
        out.shortWrite=false;
        assert(!c.call(21,a) && out.words[0]==0x54 && b.p.layerApp==1 && !b.p.layerWS);
        Broker::store(b.state,Broker::Closed);
        assert(c.call(21,a)==kIOReturnBusy && !in.prepared && !out.prepared && b.demand==1);
        puts("PASS AIR bounds, NaN, short I/O, shader classes and suspended delivery");
    }
    assert(!ws.client.clientClose() && ws.transfer(1,src,dst)==kIOReturnNotReady);
    puts("PASS client lifetime, denied opens, malformed and short I/O, CPU fallback and late replies");
}
