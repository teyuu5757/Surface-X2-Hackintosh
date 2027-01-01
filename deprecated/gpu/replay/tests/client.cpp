// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include "../../drivers/gpu/MetalBridge.h"
#include "client_mock.h"
#include <algorithm>
#include <cstdio>

int main() {
    using namespace fixture;
    using namespace m7;
    {
        // rc18, Broker::powered(). Off the native route, as it always was: the service is suspended whenever the
        // display is not lit by both, and the two states are one.
        Broker old{};
        assert(!old.suspended && !old.dark() && !old.power);
        for (unsigned bits=0;bits<8;bits++) {
            const bool system=bits&1,client=bits&2,stopped=bits&4;
            old.powered(system,client,stopped);
            const bool lit=system && client && !stopped;
            assert(old.suspended==!lit && old.dark()==!lit && !(old.power&8));
        }
        // rc29: a GPU that already runs when the display's power goes on, off and on again goes on, until the
        // display has been lit once. From then on a suspension ends the service, and at once for one that waited.
        {
            Broker s{};
            s.route();
            FirstLight early{},later{true,0};
            auto notice=[&](bool system,bool client) {
                s.powered(system,client);
                const bool first=early.ends(s.dark(),s.suspended);
                assert(later.ends(s.dark(),s.suspended)==(s.suspended!=0));
                return first;
            };
            assert(!notice(true,false) && !s.suspended && !notice(false,false) && s.suspended && !notice(false,true) && s.suspended);
            assert(early.held==2 && !early.seen && !notice(true,false) && !s.suspended);
            assert(!notice(true,true) && early.seen && !notice(true,false) && !s.suspended);
            assert(notice(false,false) && early.held==2 && !later.held);
            assert(Broker::serviceEnd(Broker::Open,false,true)==Broker::Suspend);
        }
        // On the native route, in the order of a boot. Before any notice: not lit, not suspended.
        Broker b{};
        b.route();
        assert(b.dark() && !b.suspended && b.power==(8|32));
        // The first notice, system power not on yet (or the client's): rc17 marked the service suspended here.
        b.powered(false,false);
        assert(b.dark() && !b.suspended && b.power==(8|32));
        b.powered(true,false);
        assert(b.dark() && !b.suspended && b.power==(1|4|8|32));
        // WindowServer lights the display, puts it out, the family stops the hardware: the service goes on.
        b.powered(true,true);
        assert(!b.dark() && !b.suspended && b.power==(1|2|4|8));
        b.powered(true,false);
        assert(b.dark() && !b.suspended);
        b.powered(true,true,true);
        assert(b.dark() && !b.suspended && b.power==(1|2|4|8|16|32));
        // A real sleep suspends it, and waking ends that.
        b.powered(false,true);
        assert(b.dark() && b.suspended && b.power==(2|4|8|32));
        b.powered(true,true);
        assert(!b.dark() && !b.suspended);
        // The driver's end is an end on either route.
        b.terminating=1;
        b.powered(true,true);
        assert(b.dark() && b.suspended);
        puts("PASS display power notices: off the native route the service follows the lit display; on it only a sleep after power suspends");
    }
    for (auto s : {Broker::Open,Broker::Leased}) {
        assert(!Broker::serviceEnd(s,false,false));
        assert(Broker::serviceEnd(s,true,false)==Broker::Suspend);
        assert(Broker::serviceEnd(s,false,true)==Broker::Suspend);
    }
    assert(Broker::serviceEnd(Broker::Closed,false,false)==Broker::Budget);
    assert(Broker::serviceEnd(Broker::Failed,false,false)==Broker::Failure);
    unsigned horizon=100;
    for (unsigned i=1;i<60;i++) horizon+=Broker::sampleInterval(i);
    assert(horizon>50*3600 && maxTransfers>60*60*2000 && maxTransfers<(1u<<24));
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
    assert(!ws.call(19,store) && b.p.stores[2]==1 && b.trace.data->storeKinds[7]==6 && b.drawStore[7]);
    layout[1]=8;
    assert(ws.call(19,store)==kIOReturnBadArgument);
    layout[1]=4;layout[2]=4;
    assert(ws.call(19,store)==kIOReturnBadArgument);
    layout[2]=0;
    assert(!ws.call(19,store) && !b.trace.data->storeKinds[7] && !b.drawStore[7] && b.matchStore(55,46));
    uint64_t parts[10]={7,2,2,5,1};
    IOExternalMethodArguments stats16{};
    stats16.scalarInput=parts;stats16.scalarInputCount=10;
    assert(app.call(15,stats16)==kIOReturnBadArgument);
    assert(!ws.call(15,stats16) && b.trace.data->wsStats[0]==7);
    assert(!ws.call(16,stats16) && b.trace.data->wsDetail[0]==7 && b.trace.data->wsStats[0]==7);
    assert(app.call(16,stats16)==kIOReturnBadArgument);
    parts[9]=65536;
    assert(ws.call(16,stats16)==kIOReturnBadArgument && b.trace.data->wsDetail[0]==7);
    assert(ws.call(15,stats16)==kIOReturnBadArgument && b.trace.data->wsStats[0]==7);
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
        // rc24: beside the native route it tells times and does nothing else.
        IOService panel;
        SurfaceMetalClient reader;
        name="SurfaceDrag";
        reader.connect(b,&panel,true);reader.attached();
        IOExternalMethodArguments hello{};
        uint64_t live=0;
        hello.scalarOutput=&live;hello.scalarOutputCount=1;
        const unsigned received=b.received;
        assert(!reader.externalMethod(0,&hello,nullptr,nullptr,nullptr) && live==1 && !reader.externalMethod(33,&req,nullptr,nullptr,nullptr));
        for (unsigned op=1;op<64;op++) if (op!=33 && op!=34 && op!=35)
            assert(reader.externalMethod(op,&req,nullptr,nullptr,nullptr)==kIOReturnNotPermitted);
        assert(b.received==received && !reader.clientClose());
        reader.free();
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
        // Traced programs. Each case changes one word of a legal request.
        for (unsigned i=0;i<4200;i++) {
            float f=float(i);unsigned x=0;memcpy(&x,&f,4);
            assert(layerWhole(x)==(i<=4096 ? i:~0u));
            f+=.5f;memcpy(&x,&f,4);assert(layerWhole(x)==~0u);
            f=-float(i+1);memcpy(&x,&f,4);assert(layerWhole(x)==~0u);
        }
        assert(layerWhole(0x7fc00000)==~0u && layerWhole(0x7f800000)==~0u && layerWhole(1)==~0u && layerWhole(0x80000000)==~0u);
        memset(v,0,4096);
        v[22]=v[23]=layerFloat(1);v[1]=1|1u<<16;
        info[3]=8;
        const unsigned before=b.p.count;
        assert(!c.call(21,a) && b.p.count==before+1);
        const unsigned nan=0x7fc00000;
        const unsigned bad[][2]={{0,1},{0,~0u},{1,2|1u<<16},{1,1|2u<<16},{1,~0u},{2,1},{4,1},{8,~0u},{13,1|2u<<16},
            {16,nan},{19,nan},{20,nan},{20,layerFloat(1)},{20,0xbf800000},{21,layerFloat(1)},{22,layerFloat(2881)},
            {22,0x3f000000},{23,layerFloat(2)},{23,0},{25,0x7f800000},{28,193},{28,~0u},{29,2},{64,nan},{159,nan}};
        for (auto &q:bad) {
            unsigned old=v[q[0]];v[q[0]]=q[1];
            assert(c.call(21,a)==kIOReturnBadArgument && b.p.count==before+1);v[q[0]]=old;
        }
        info[3]=12;assert(c.call(21,a)==kIOReturnBadArgument); // texel size belongs to each image
        info[3]=16;assert(c.call(21,a)==kIOReturnBadArgument);
        info[3]=10;assert(c.call(21,a)==kIOReturnBadArgument); // half a row
        info[3]=8;assert(b.p.count==before+1);
        // The shader limits these itself.
        for (unsigned k:{30,160,415,416,799,1023}) v[k]=~0u;
        v[28]=192;
        assert(!c.call(21,a) && b.p.count==before+2);
        {
            Shape s{panelWidth,1920,4,0,1024,1};
            v[22]=layerFloat(panelWidth);v[23]=layerFloat(1920);v[28]=6;
            assert(programData(v,s));
            v[28]=7;assert(!programData(v,s)); // operations times pixels
            v[23]=layerFloat(1);v[28]=192;assert(programData(v,s));
            v[1]=1024|1u<<16;assert(programData(v,s));
            v[2]=1;assert(!programData(v,s)); // eight bytes per texel
            v[1]=512|1u<<16;assert(programData(v,s));
            v[4]=1023;assert(programData(v,s));v[4]=1024;assert(!programData(v,s));
        }
        Broker::store(b.state,Broker::Closed);
        assert(c.call(21,a)==kIOReturnBusy && !in.prepared && !out.prepared && b.demand==1);
        puts("PASS AIR bounds, NaN, short I/O, shader classes and suspended delivery");
    }
    {
        // Several draws, one window. The caller's rows and each distinct
        // source cross once, and nothing outside the window is touched.
        static unsigned clock;
        static std::vector<LayerSpan> spans;
        static std::vector<unsigned> firsts;
        static unsigned failAt;
        clock=0;failAt=~0u;
        Broker b;Connection c(b),app(b,false);
        alignas(64) static unsigned u[1024];
        b.uniforms=u;b.context=&b;b.input=input.data();b.output=output.data();
        b.trace.stamp=[] {return ++clock;};
        b.now=[](void *) {return clock;};
        b.run=[](void *p,Job job,Shape s) {
            auto &b=*static_cast<Broker *>(p);
            assert(job==LayerDraw && layerData(b.uniforms,s));
            if (b.p.count==failAt) {b.p.error=6;return false;}
            ++b.p.count;clock+=400;
            spans.push_back(b.span);
            const auto *src=reinterpret_cast<unsigned *>(b.input);
            firsts.push_back(src[0]);
            const unsigned words=s.x&2 ? 2:1,x0=layerWhole(b.uniforms[20]),y0=layerWhole(b.uniforms[21]),
                x1=layerWhole(b.uniforms[22]),y1=layerWhole(b.uniforms[23]);
            auto *dst=reinterpret_cast<unsigned *>(b.output);
            for (unsigned y=y0;y<y1;y++) for (unsigned x=x0*words;x<x1*words;x++) dst[y*2880*words+x]+=src[0];
            return true;
        };
        Broker::store(b.state,Broker::Open);
        constexpr unsigned head=LayerBatch::head/4;
        Descriptor in(LayerBatch::head+64),out(8192);
        uint64_t info[6]={4,5,100,40,1024,0},done=99;
        IOExternalMethodArguments a{};
        a.scalarInput=info;a.scalarInputCount=6;a.scalarOutput=&done;a.scalarOutputCount=1;
        a.structureInputDescriptor=&in;a.structureOutputDescriptor=&out;
        assert(c.query()==1 && app.query()==1);
        auto table=[&](unsigned i) {return in.words.data()+4*i;};
        auto page=[&](unsigned i) {return in.words.data()+1024*(i+1);};
        auto reset=[&](unsigned half=0) {
            std::fill(in.words.begin(),in.words.end(),0u);
            for (unsigned i=0;i<2048;i++) out.words[i]=i*7;
            const unsigned sources[]={4,4,9,4};
            for (unsigned i=0;i<4;i++) {
                auto *t=table(i);t[0]=8|half*2;t[1]=t[2]=1;t[3]=sources[i];
                auto *v=page(i);v[1]=1|1u<<16;
                v[20]=layerFloat(100+i);v[21]=layerFloat(i);v[22]=layerFloat(140);v[23]=layerFloat(5);
            }
            in.words[head+4]=1000;in.words[head+9]=100000;
            spans.clear();firsts.clear();
        };
        const auto check=[&](unsigned jobs,unsigned words=1) {
            for (unsigned i=0;i<2048;i++) {
                const unsigned x=i%256/words,y=i/256;
                unsigned want=i*7;
                for (unsigned k=0;k<jobs;k++) if (x>=100+k && x<140 && y>=k && y<5) want+=k==2 ? 100000:1000;
                assert(out.words[i]==want);
            }
        };
        reset();
        assert(!c.call(36,a) && done==4 && a.structureOutputDescriptorSize==8192 && !in.prepared && !out.prepared);
        check(4);
        assert(b.p.batches==1 && !b.p.yields && b.p.layerWS==4 && b.p.wsDraw==4 && b.p.programs==4 && b.p.count==4 && b.delivered==1);
        assert(spans.size()==4 && firsts==std::vector<unsigned>({1000,1000,100000,1000}));
        for (unsigned i=0;i<4;i++) assert(spans[i].left==400 && spans[i].bytes==160 && spans[i].enter==!i &&
            spans[i].leave==(i==3) && spans[i].source==(i!=1));
        assert(b.span.enter && b.span.leave && b.span.source && !b.span.bytes && b.p.batchKiB==2);
        // The same window at eight bytes per pixel.
        info[2]=50;info[3]=20;info[4]=1024;info[5]=1;
        reset(1);
        for (unsigned i=0;i<4;i++) {page(i)[20]=layerFloat(50+i);page(i)[22]=layerFloat(70);}
        assert(!app.call(36,a) && done==4 && b.p.halfApp==4 && b.p.layerApp==4);
        assert(spans[0].left==400 && spans[0].bytes==160);
        info[2]=100;info[3]=40;info[5]=0;
        // Another client is waiting: stop after a millisecond, report progress.
        reset();
        b.queued=1;
        assert(!c.call(36,a) && done==4 && !b.p.yields);
        clock=0;reset();
        for (unsigned i=0;i<4;i++) page(i)[20]=layerFloat(100+i);
        b.urgent=1;
        assert(!c.call(36,a) && done==1 && b.p.yields==1 && spans.size()==1 && spans[0].enter && spans[0].leave);
        check(1);
        b.urgent=b.queued=0;
        // Requests which are refused before or between jobs leave the caller's pixels alone.
        const auto refuse=[&](int code=kIOReturnBadArgument) {
            const auto old=out.words;const auto ws=b.p.layerWS;
            assert(c.call(36,a)==code && !in.prepared && !out.prepared && out.words==old && b.p.layerWS==ws);
            assert(Broker::read(b.state)==Broker::Open && b.span.enter && !b.span.bytes);
        };
        reset();
        // No memory for the tables: the lease is not taken.
        {
            const auto old=out.words;const auto n=b.p.count,heaped=heap.taken;
            heap.refuse=1;
            assert(c.call(36,a)==kIOReturnNoMemory && !in.prepared && !out.prepared && out.words==old && b.p.count==n);
            assert(!heap.live && heap.taken==heaped && Broker::read(b.state)==Broker::Open);
        }
        const uint64_t wrong[][2]={{0,0},{0,33},{1,0},{1,1921},{1,9},{2,2880},{2,2841},{2,1ull<<32|100},{3,0},{3,2881},
            {4,1000},{4,512},{4,11584},{5,2},{5,1}};
        for (auto &w:wrong) {const auto old=info[w[0]];info[w[0]]=w[1];refuse();info[w[0]]=old;}
        const unsigned rows[][3]={{0,0,16},{0,0,10},{0,1,0},{0,1,4097},{0,2,17},{0,3,16},{0,3,~0u},{2,3,~0u-3},{3,1,13}};
        for (auto &w:rows) {auto &t=table(w[0])[w[1]];const auto old=t;t=w[2];const auto n=b.p.count;refuse();assert(b.p.count==n);t=old;}
        const unsigned words[][3]={{0,20,layerFloat(99)},{0,22,layerFloat(141)},{0,23,layerFloat(6)},{0,23,0},{0,20,0x7fc00000},
            {0,1,2|1u<<16},{0,28,193},{3,22,layerFloat(141)},{3,0,1}};
        for (auto &w:words) {auto &v=page(w[0])[w[1]];const auto old=v;v=w[2];refuse();v=old;}
        in.shortRead=true;refuse();in.shortRead=false;
        out.shortRead=true;refuse();out.shortRead=false;
        a.scalarOutputCount=0;refuse();a.scalarOutputCount=1;
        a.scalarInputCount=5;refuse();a.scalarInputCount=6;
        a.structureInputDescriptor=&out;refuse();a.structureInputDescriptor=&in;
        Descriptor small(LayerBatch::head);a.structureInputDescriptor=&small;refuse();a.structureInputDescriptor=&in;
        Descriptor shorter(5120);a.structureOutputDescriptor=&shorter;refuse();a.structureOutputDescriptor=&out;
        // A lease that never comes back is given up. One that does is taken.
        b.rest=[](unsigned us) {clock+=us;};
        assert(b.claim());
        clock=0;
        assert(c.call(36,a)==kIOReturnBusy && clock>=16000 && clock<18000 && !b.queued);
        static Broker *shared;
        shared=&b;clock=0;
        b.rest=[](unsigned us) {assert(shared->queued==1);clock+=us;if (clock>=500) {shared->rest=nullptr;shared->release();}};
        assert(!c.call(36,a) && done==4 && !b.queued);
        // A GPU fault ends the service and publishes nothing.
        reset();
        failAt=b.p.count+2;
        const auto old=out.words;
        assert(c.call(36,a)==kIOReturnIOError && out.words==old && Broker::read(b.state)==Broker::Failed);
        assert(c.call(36,a)==kIOReturnBusy && !b.queued);
        puts("PASS batched draws, one transfer, window bounds, giving way and faults");
        // The same requests as chains. A chain runs its jobs in order, reads
        // its constants from the lanes and its texels where the link says.
        b.p={};b.urgent=b.queued=0;b.rest=nullptr;failAt=~0u;clock=0;
        Broker::store(b.state,Broker::Open);
        std::vector<uint8_t> lanes(maxChain*laneBytes);
        static std::vector<unsigned> chains,wide;  // WIDE: what the CPU wrote for a job
        static unsigned spoil;
        chains.clear();spoil=0;
        b.lanes=lanes.data();
        b.chain=[](void *p,const Link *l,unsigned n) {
            auto &b=*static_cast<Broker *>(p);
            chains.push_back(n);
            uint64_t work=0;
            for (unsigned i=0;i<n;i++) {
                auto *u=reinterpret_cast<unsigned *>(b.lanes+i*laneBytes+laneData);
                assert(l[i].job==LayerDraw && l[i].window==LayerWindows && layerData(u,l[i].shape) && !(l[i].offset&4095));
                assert(l[i].offset+l[i].shape.layerSourceBytes()<=panelBytes && l[i].textured);
                wide.push_back(l[i].fresh);
                work+=layerWork(u,l[i].shape);
                if (b.p.count==failAt) {b.p.error=6;return false;}
                ++b.p.count;clock+=100;
                const unsigned px=*reinterpret_cast<unsigned *>(b.input+l[i].offset);
                const unsigned words=l[i].shape.x&2 ? 2:1;
                auto *dst=reinterpret_cast<unsigned *>(b.output);
                for (unsigned y=layerWhole(u[21]);y<layerWhole(u[23]);y++)
                    for (unsigned x=layerWhole(u[20])*words;x<layerWhole(u[22])*words;x++) dst[y*2880*words+x]+=px;
            }
            assert(n==1 || work<=programBudget);
            if (spoil && !--spoil) ++reinterpret_cast<unsigned *>(b.output)[4*2880+139];
            b.p.chains++;
            spans.push_back(b.span);
            return true;
        };
        reset();
        assert(!c.call(36,a) && done==4 && b.p.chainChecked==1 && !b.p.chainOff && b.p.count==8 && b.p.layerWS==4);
        assert(chains==std::vector<unsigned>({4}) && spans.size()==5 && spans[4].enter && spans[4].leave && spans[4].bytes==160);
        check(4);
        for (unsigned half=0;half<2;half++) {
            reset(half);chains.clear();const auto n=b.p.count;
            if (half) {info[2]=50;info[3]=20;info[5]=1;for (unsigned i=0;i<4;i++) {page(i)[20]=layerFloat(50+i);page(i)[22]=layerFloat(70);}}
            assert(!c.call(36,a) && done==4 && chains==std::vector<unsigned>({4}) && b.p.count==n+4 && b.p.chained==8+4*half);
            if (!half) check(4);
            assert(spans.size()==1 && spans[0].enter && spans[0].leave && !b.loose);
        }
        info[2]=100;info[3]=40;info[5]=0;
        // One request alone gains nothing, and keeps the plain path.
        reset();chains.clear();info[0]=1;
        assert(!c.call(36,a) && done==1 && chains.empty() && spans.size()==1);
        info[0]=4;
        // A chain is no longer than the largest single job may be. Between
        // two of them others get their turn.
        const auto heavy=[&] {
            for (unsigned i=0;i<4;i++) {
                page(i)[21]=0;page(i)[23]=layerFloat(1920);page(i)[28]=192;
                page(i)[20]=layerFloat(100);page(i)[22]=layerFloat(140);
            }
        };
        Descriptor tall(1920*1024);
        a.structureOutputDescriptor=&tall;info[1]=1920;
        reset();heavy();chains.clear();
        assert(!c.call(36,a) && done==4 && chains==std::vector<unsigned>({2,2}));
        assert(spans.size()==2 && spans[0].enter && !spans[0].leave && !spans[1].enter && spans[1].leave);
        reset();heavy();chains.clear();b.urgent=1;
        assert(!c.call(36,a) && done==2 && chains==std::vector<unsigned>({2}) && spans[0].leave && b.p.yields==1);
        b.urgent=0;info[1]=5;a.structureOutputDescriptor=&out;
        // The number of lanes, and texels that do not fit next to each other.
        Descriptor longer(LayerBatch::head+64);
        a.structureInputDescriptor=&longer;info[0]=20;
        reset();
        for (unsigned i=0;i<20;i++) {
            memcpy(longer.words.data()+4*i,table(0),16);
            memcpy(longer.words.data()+1024*(i+1),page(0),4096);
        }
        longer.words[head+4]=3;chains.clear();
        assert(!c.call(36,a) && done==20 && chains==std::vector<unsigned>({16,4}));
        for (unsigned y=0;y<5;y++) assert(out.words[y*256+100]==(y*256+100)*7+60);
        Descriptor large(LayerBatch::head+4*2880*900*3);
        a.structureInputDescriptor=&large;info[0]=4;
        reset();
        for (unsigned i=0;i<4;i++) {
            auto *to=large.words.data()+4*i;
            to[0]=8;to[1]=2880;to[2]=900;to[3]=2880*900*(i%3);
            memcpy(large.words.data()+1024*(i+1),page(i),4096);
            if (i<3) large.words[head+2880*900*i]=1000*(i+1);
        }
        chains.clear();
        assert(!c.call(36,a) && done==4 && chains==std::vector<unsigned>({2,2}));
        assert(out.words[4*256+139]==(4*256+139)*7+7000);
        // The same first texel with more of them is another copy.
        for (unsigned i=0;i<4;i++) {
            auto *to=large.words.data()+4*i;
            to[1]=1024;to[2]=i<2 ? 1:4;to[3]=0;
            large.words[1024*(i+1)+1]=1024|(i<2 ? 1:4)<<16;
        }
        chains.clear();wide.clear();
        assert(!c.call(36,a) && done==4 && chains==std::vector<unsigned>({4}));
        assert(wide==std::vector<unsigned>({4096,0,16384,0}));
        a.structureInputDescriptor=&in;
        // A bad job after good ones. Nothing is handed out.
        reset();page(3)[22]=layerFloat(141);chains.clear();
        {const auto n=b.p.count;refuse();assert(b.p.count==n && chains.empty() && spans.empty());}
        // A wrong chain is found by the first request and is the last one.
        b.p.chainChecked=0;reset();chains.clear();spoil=1;
        assert(!c.call(36,a) && done==4 && b.p.chainOff==1 && !b.p.chainChecked && chains.size()==1 && spans.size()==9);
        check(4);
        reset();chains.clear();
        assert(!c.call(36,a) && done==4 && chains.empty());check(4);
        // Later requests are compared as well.
        b.p.chainOff=0;b.p.chainChecked=1;b.p.batches=511;spoil=0;reset();chains.clear();
        assert(!c.call(36,a) && b.p.batches==512 && chains.size()==1 && spans.size()==1);
        reset();chains.clear();
        assert(!c.call(36,a) && b.p.chainChecked==2 && chains.size()==1 && spans.size()==5);check(4);
        reset();failAt=b.p.count+2;
        {
            const auto old=out.words;
            assert(c.call(36,a)==kIOReturnIOError && out.words==old && Broker::read(b.state)==Broker::Failed);
        }
        puts("PASS chained draws: budget, lanes, packed texels, giving way, comparison and faults");
    }
    {
        // Selector 37: what a request may name, and that everything is let go.
        using fixture::caller;
        static unsigned held,failPlace,failLift;
        static bool failStore;
        static std::vector<unsigned> jobs;
        static FrameSource window[LayerWindows];
        held=0;failPlace=failLift=0;failStore=false;
        Broker b;Connection c(b),app(b,false);
        alignas(64) static unsigned u[1024];
        b.uniforms=u;b.context=&b;b.input=input.data();b.output=output.data();
        b.p.proven=1;
        b.place=[](void *,unsigned w,const FrameSource &s,unsigned bytes) {
            assert(!window[w].memory && s.memory && bytes && !(bytes&4095));
            if (failPlace && !--failPlace) return false;
            assert(s.hold(s.memory));window[w]=s;++held;return true;
        };
        b.lift=[](void *p,unsigned w) {
            assert(window[w].memory);
            if (failLift && !--failLift) {static_cast<Broker *>(p)->p.error=16;return false;}
            window[w].drop(window[w].memory);window[w]={};--held;return true;
        };
        b.expose=[](void *,unsigned left,unsigned bytes,unsigned top,unsigned rows) {
            assert(left+bytes<=packedRow && top+rows<=panelHeight);
        };
        static unsigned settled;settled=0;
        b.settle=[](void *) {++settled;};
        // Clean, store, clean: the only order that keeps no line of the CPU.
        b.tidy=[](void *,uint8_t *p,unsigned row,unsigned bytes,unsigned rows) {
            assert(caller.mapped==1 && (row==packedRow ? bytes==packedRow && rows==1700:row==1024 && bytes==64 && rows==8) && caller.find(uintptr_t(p),row*(rows-1)+bytes));
            jobs.push_back(100);
        };
        b.run=[](void *p,Job job,Shape s) {
            auto &b=*static_cast<Broker *>(p);
            ++b.p.count;jobs.push_back(job);
            auto *out=reinterpret_cast<unsigned *>(b.output);
            const auto at=[&](unsigned w) {return static_cast<Descriptor *>(window[w].memory)->bytes;};
            if (job==LayerDraw) {
                assert(b.span.imported==!!window[ImageWindow].memory && !b.span.enter && !b.span.leave);
                out[layerWhole(b.uniforms[20])]=b.span.imported ? *reinterpret_cast<unsigned *>(at(ImageWindow)):*reinterpret_cast<unsigned *>(b.input);
                return true;
            }
            if (job==LayerStore && failStore) {b.p.error=6;return false;}
            for (unsigned y=0;y<s.visibleH;y++) {
                auto *r=b.output+(s.y+y-s.sourceOffset)*packedRow+4*s.x;
                if (job==LayerFill) for (unsigned x=0;x<s.visibleW;x++) memcpy(r+4*x,&b.span.color,4);
                else {
                    auto *m=at(job==LayerStore ? ExportWindow:ImportWindow)+uint64_t(s.y+y)*s.w*4+4*s.x;
                    if (job==LayerStore) memcpy(m,r,s.visibleW*4);else memcpy(r,m,s.visibleW*4);
                }
            }
            return true;
        };
        Broker::store(b.state,Broker::Open);
        assert(c.query()==1 && app.query()==1);
        constexpr unsigned pages=1<<20;
        auto *mem=static_cast<unsigned *>(aligned_alloc(16384,3*pages));
        for (unsigned i=0;i<3*pages/4;i++) mem[i]=i*0x9e3779b1u;
        caller.ranges={{reinterpret_cast<unsigned char *>(mem),3*pages,true}};
        const auto place=[&](unsigned i) {return LayerPlan::Place{uintptr_t(mem)+i*pages,1024,1024};};
        Descriptor in(LayerBatch::head+64),out(8192);
        uint64_t info[6]={2,8,0,16,1024,0},done=9;
        IOExternalMethodArguments a{};
        a.scalarInput=info;a.scalarInputCount=6;a.scalarOutput=&done;a.scalarOutputCount=1;a.structureInputDescriptor=&in;
        auto &plan=*reinterpret_cast<LayerPlan *>(in.words.data()+LayerPlan::word);
        const auto reset=[&] {
            std::fill(in.words.begin(),in.words.end(),0u);
            plan.loads=plan.images=1;plan.top=4;plan.store=1;
            plan.load[0]={place(0),0,4,16,8,0,1};
            plan.image[0]={place(1).address,256*4,256};plan.stage=place(2);plan.target=place(0);
            for (unsigned i=0;i<2;i++) {
                auto *t=in.words.data()+4*i,*v=in.words.data()+1024*(i+1);
                t[0]=8;t[1]=t[2]=i ? 1:256;t[3]=i ? 3:LayerPlan::imported;
                v[1]=t[1]|t[2]<<16;v[22]=layerFloat(16);v[23]=layerFloat(8);
            }
            in.words[LayerBatch::head/4+3]=0xfeedc0de;
            jobs.clear();
        };
        const auto clean=[&](int code) {
            assert(!caller.live && !caller.wired && !caller.mapped && !in.prepared && done==(code ? 0:2));
            assert(Broker::read(b.state)==(b.p.error ? Broker::Failed:Broker::Open) && (b.p.error || !held));
        };
        const auto refuse=[&](int code=kIOReturnBadArgument) {
            const std::vector<unsigned> old(mem,mem+3*pages/4);
            done=0;
            const int rc=c.call(37,a);
            assert(rc==code);clean(code);
            assert(!memcmp(mem,old.data(),3*pages));
        };
        reset();
        assert(!c.call(37,a));clean(0);
        assert(jobs==std::vector<unsigned>({LayerLoad,LayerDraw,LayerDraw,100,LayerStore,100}) && mem[4*256]==0xfeedc0de && !settled);
        assert(b.p.directs==1 && b.p.images==1 && b.p.batches==1 && b.p.layerWS==2 && b.p.directKiB==257);
        // Before anything is wired or sent.
        const auto word=[&](unsigned i) {return LayerPlan::word+i;};
        const unsigned load=word(4),image=word(44),stage=word(76),target=word(80);
        assert(&plan.load[0].x==in.words.data()+load+4 && &plan.image[0].pitch==in.words.data()+image+2 &&
               &plan.stage.pitch==in.words.data()+stage+2 && &plan.target.height==in.words.data()+target+3);
        const unsigned wrong[][2]={{word(0),0},{word(0),5},{word(1),9},{word(1),0},{word(2),1920},{word(2),5},{word(3),2},
            {load,1},{load,unsigned(uintptr_t(mem))+64},{load+1,1u<<16},{load+2,0},{load+2,1000},{load+2,11584},{load+3,0},{load+3,1921},{load+3,11},
            {load+4,1},{load+5,3},{load+6,15},{load+6,17},{load+6,0},{load+6,~0u},{load+7,7},{load+7,9},{load+7,~0u-3},{load+9,2},
            {image,2},{image+1,~0u},{image+2,0},{image+2,1022},{image+2,32772},{image+3,0},{image+3,4097},{image+3,200},
            {stage,8},{stage+2,1008},{stage+2,0},{stage+3,11},{target,12},{target+1,1u<<15},{target+2,1000},{target+3,8},
            {1,257},{2,4097},{3,LayerPlan::imported+1},{3,~0u},{3,LayerPlan::imported-1},{0,10},{0,16},{7,16},{7,~0u-14}};
        const auto count=b.p.count,taken=caller.taken;
        for (auto &w:wrong) {reset();in.words[w[0]]=w[1];refuse();assert(b.p.count==count && caller.taken==taken);}
        // Loads after the first may be smaller, but stay inside.
        reset();plan.loads=2;plan.load[1]={place(2),3,5,4,2,0,1};
        assert(!c.call(37,a));clean(0);
        const unsigned inner[][2]={{load+14,14},{load+15,3},{load+15,11},{load+16,14},{load+17,9}};
        for (auto &w:inner) {reset();plan.loads=2;plan.load[1]={place(2),3,5,4,2,0,1};in.words[w[0]]=w[1];refuse();}
        const uint64_t scalars[][2]={{0,0},{0,33},{1,0},{1,9},{2,1},{3,17},{3,0},{5,1}};
        for (auto &w:scalars) {reset();const auto old=info[w[0]];info[w[0]]=w[1];refuse();info[w[0]]=old;}
        reset();
        a.structureOutputDescriptor=&out;refuse();a.structureOutputDescriptor=nullptr;
        a.scalarOutputCount=0;refuse();a.scalarOutputCount=1;
        a.scalarInputCount=5;refuse();a.scalarInputCount=6;
        in.shortRead=true;refuse();in.shortRead=false;
        in.words[1024+20]=layerFloat(17);refuse();     // a draw beyond the window, found under the lease
        reset();in.words[2048+23]=layerFloat(9);refuse(); // after the first one was drawn
        // No memory for the tables: nothing is wired, counted or sent.
        {
            reset();
            const auto before=b.p.count,wires=caller.taken,heaped=heap.taken;
            heap.refuse=1;refuse(kIOReturnNoMemory);
            assert(!heap.refuse && !heap.live && heap.taken==heaped && b.p.count==before && caller.taken==wires);
            reset();
            assert(!c.call(37,a) && !heap.live && heap.taken==heaped+1);clean(0);
        }
        // No service: refused as busy, and nothing of the caller is wired.
        {
            reset();
            const auto wires=caller.taken,count=b.p.count;
            const std::vector<unsigned> old(mem,mem+3*pages/4);
            for (unsigned state:{unsigned(Broker::Closed),unsigned(Broker::Failed)}) {
                Broker::store(b.state,state);
                done=9;
                assert(c.call(37,a)==kIOReturnBusy && !done && caller.taken==wires && !caller.wired && !caller.live);
                assert(!heap.live && !in.prepared && b.p.count==count && Broker::read(b.state)==state);
                assert(!memcmp(mem,old.data(),3*pages));
            }
            Broker::store(b.state,Broker::Open);
            assert(!c.call(37,a) && caller.taken>wires);clean(0);
        }
        // Pages that cannot be wired, in every position.
        for (unsigned i=1;i<=2;i++) {reset();caller.refuse=i;refuse(kIOReturnNoMemory);}
        reset();plan.target.address=uintptr_t(mem)+3*pages;refuse(kIOReturnNoMemory);
        assert(b.p.directWhy==3 && !b.p.error);
        // Windows that cannot be mapped. The third is the store.
        for (unsigned i=1;i<=3;i++) {reset();failPlace=i;refuse(kIOReturnNoMemory);}
        // Only a waiting display makes the stage necessary.
        reset();plan.stage.address=uintptr_t(mem)+3*pages;
        assert(!c.call(37,a));clean(0);
        reset();plan.stage.address=uintptr_t(mem)+3*pages;b.urgent=1;refuse(kIOReturnNoMemory);b.urgent=0;
        // The CPU left its own pixels in the private result.
        reset();b.loose=true;assert(!c.call(37,a) && settled==1 && !b.loose);clean(0);
        const auto before=b.p.count;
        reset();done=0;
        assert(app.call(37,a)==kIOReturnUnsupported);
        b.settle=nullptr;refuse(kIOReturnUnsupported);b.settle=[](void *) {++settled;};
        b.p.directOff=1;refuse(kIOReturnUnsupported);b.p.directOff=0;
        assert(b.p.count==before);
        // The store fails, but the finished pixels are not lost.
        reset();failStore=true;mem[4*256]=0;done=0;
        assert(!c.call(37,a) && done==2 && b.p.rescued==1 && mem[4*256]==0xfeedc0de && b.p.error && held==1);
        window[ExportWindow].drop(window[ExportWindow].memory);window[ExportWindow]={};held=0;failStore=false;
        done=0;refuse(kIOReturnBusy);
        // A window that does not close ends the service. A load leaves nothing.
        b.p.error=0;Broker::store(b.state,Broker::Open);
        reset();failLift=1;done=0;
        {
            const std::vector<unsigned> old(mem,mem+3*pages/4);
            assert(c.call(37,a)==kIOReturnIOError && b.p.error && !memcmp(mem,old.data(),3*pages));
            window[ImportWindow].drop(window[ImportWindow].memory);window[ImportWindow]={};held=0;
        }
        assert(!caller.live && !caller.wired);
        // The same as chains. Every image of a chain has a window of its own,
        // and all of them are gone before the result is stored.
        std::vector<uint8_t> lanes(maxChain*laneBytes);
        static std::vector<unsigned> chains;
        static unsigned change,spoil;
        change=spoil=0;chains.clear();failLift=failPlace=0;
        b.p={};b.p.proven=1;Broker::store(b.state,Broker::Open);
        b.lanes=lanes.data();
        b.chain=[](void *p,const Link *l,unsigned n) {
            auto &b=*static_cast<Broker *>(p);
            auto *out=reinterpret_cast<unsigned *>(b.output);
            assert(!window[ExportWindow].memory && !window[ImageWindow].memory && !b.span.enter && !b.span.leave);
            chains.push_back(n);
            for (unsigned i=0;i<n;i++) {
                const auto &s=l[i].shape;
                const auto *m=l[i].window<LayerWindows ? static_cast<Descriptor *>(window[l[i].window].memory)->bytes:b.input;
                ++b.p.count;jobs.push_back(l[i].job);
                if (l[i].job==LayerDraw) {
                    auto *u=reinterpret_cast<unsigned *>(b.lanes+i*laneBytes+laneData);
                    assert(layerData(u,s));
                    if (b.p.count==change) reinterpret_cast<unsigned *>(const_cast<uint8_t *>(m))[0]^=255;
                    out[layerWhole(u[20])]=*reinterpret_cast<const unsigned *>(m+l[i].offset);
                } else for (unsigned y=0;y<s.visibleH;y++) for (unsigned x=0;x<s.visibleW;x++)
                    memcpy(b.output+(s.y+y-s.sourceOffset)*packedRow+4*(s.x+x),l[i].job==LayerFill ? &l[i].color:
                        reinterpret_cast<const unsigned *>(m+(s.y+y)*uint64_t(s.w)*4)+s.x+x,4);
            }
            if (spoil && !--spoil) out[7]^=1;
            b.p.chains++;
            return true;
        };
        reset();mem[4*256]=0;
        assert(!c.call(37,a));clean(0);
        assert(chains==std::vector<unsigned>({3}) && b.p.chainChecked==1 && jobs.size()==9 && b.p.images==2 && mem[4*256]==0xfeedc0de);
        reset();chains.clear();mem[4*256]=0;
        const unsigned at=caller.taken;
        assert(!c.call(37,a));clean(0);
        assert(jobs==std::vector<unsigned>({LayerLoad,LayerDraw,LayerDraw,100,LayerStore,100}) && mem[4*256]==0xfeedc0de);
        assert(caller.taken-at==2 && b.p.images==3 && b.p.chained==6);
        // Every sixteenth request goes job by job, to compare a load.
        b.p.directs=15;reset();chains.clear();
        assert(!c.call(37,a) && chains.empty());clean(0);
        // More images than windows. One that is used again keeps its window.
        const auto many=[&] {
            reset();plan.images=8;info[0]=10;
            for (unsigned i=0;i<8;i++) plan.image[i]={place(1).address+i*4096,256,16};
            for (unsigned i=0;i<10;i++) {
                auto *t=in.words.data()+4*i;memcpy(in.words.data()+1024*(i+1),in.words.data()+1024,4096);
                auto *v=in.words.data()+1024*(i+1);
                t[0]=8;t[1]=t[2]=16;t[3]=LayerPlan::imported+(i<2 ? 0:i-2);
                v[1]=16|16u<<16;v[20]=layerFloat(i);
            }
        };
        many();chains.clear();
        {
            const auto n=b.p.images;
            assert(!c.call(37,a) && done==10);
            assert(chains==std::vector<unsigned>({8,3}) && b.p.images==n+8 && !held && !caller.wired);
            for (unsigned i=0;i<10;i++) assert(mem[4*256+i]==mem[(1<<18)+(i<2 ? 0:i-2)*1024]);
        }
        // A window of a chain that cannot be filled, in every position.
        for (unsigned i=1;i<=9;i++) {
            many();failPlace=i;
            const std::vector<unsigned> old(mem,mem+3*pages/4);
            done=0;
            assert(c.call(37,a)==kIOReturnNoMemory && !done && !held && !caller.wired && !b.p.error);
            assert(!memcmp(mem,old.data(),3*pages));
        }
        failPlace=0;
        many();in.words[1024*9+23]=layerFloat(9);
        assert(c.call(37,a)==kIOReturnBadArgument && !held && !caller.wired && !b.p.error);
        // Loads count as well: three of nearly five million pixels each.
        {
            Descriptor big(LayerBatch::head+64);
            std::vector<unsigned> old(mem,mem+3*pages/4);
            auto *room=static_cast<unsigned *>(aligned_alloc(16384,panelBytes));
            memset(room,0,panelBytes);
            caller.ranges.push_back({reinterpret_cast<unsigned char *>(room),panelBytes,true});
            uint64_t whole[]={1,1700,0,2880,packedRow,0};
            const LayerPlan::Place all{uintptr_t(room),packedRow,1920};
            reset();
            memcpy(big.words.data(),in.words.data(),8192);
            auto &p=*reinterpret_cast<LayerPlan *>(big.words.data()+LayerPlan::word);
            p.loads=3;p.images=0;p.top=0;p.stage=p.target=all;
            for (unsigned i=0;i<3;i++) p.load[i]={all,0,0,2880,i<2 ? 1700u:10u,0,1};
            big.words[0]=8;big.words[1]=big.words[2]=1;big.words[3]=0;big.words[1024+1]=1|1u<<16;
            big.words[LayerBatch::head/4]=7;
            a.scalarInput=whole;a.structureInputDescriptor=&big;chains.clear();
            assert(!c.call(37,a) && done==1 && chains==std::vector<unsigned>({1,1,2}) && room[0]==7);
            a.scalarInput=info;a.structureInputDescriptor=&in;
            caller.ranges.pop_back();free(room);
        }
        // Constants are checked where the GPU reads them.
        // Neither the first request nor every 16th, which run job by job.
        info[0]=2;
        b.p.chainChecked=1;b.p.batches=1;b.p.directs=1;
        reset();chains.clear();
        assert(!c.call(37,a) && done==2 && !chains.empty());clean(0);
        reset();in.words[2048+28]=193;chains.clear();
        assert(c.call(37,a)==kIOReturnBadArgument && !held && !caller.wired && chains.empty());
        {
            // The result only leaves alone, after the last wait for a draw.
            Link pair[2];
            for (auto &l:pair) {l.job=LayerLoad;l.shape={256,256,0,4,16,8,4};l.window=ImageWindow;}
            assert(pair[0].shape.valid(LayerLoad) && pair[0].shape.valid(LayerStore));
            pair[1].job=LayerStore;
            const auto count=b.p.count;
            assert(!b.execute(pair,2) && b.p.count==count && chains.empty());
        }
        // A changing image is no evidence against chains. A wrong pixel is.
        info[0]=2;
        b.p.chainChecked=0;reset();in.words[2048+20]=layerFloat(1);change=b.p.count+5;
        assert(!c.call(37,a) && !b.p.chainOff && !b.p.chainChecked);clean(0);
        change=0;reset();spoil=1;chains.clear();mem[4*256]=0;
        assert(!c.call(37,a) && b.p.chainOff && !b.p.chainChecked && mem[4*256]==0xfeedc0de);clean(0);
        reset();chains.clear();
        assert(!c.call(37,a) && chains.empty());clean(0);
        // One that does not close ends the service, with nothing stored.
        b.p.chainOff=0;b.p.chainChecked=1;b.p.batches=1;reset();failLift=1;done=0;
        {
            const std::vector<unsigned> old(mem,mem+3*pages/4);
            assert(c.call(37,a)==kIOReturnIOError && b.p.error && !done && !memcmp(mem,old.data(),3*pages));
            for (auto &w:window) if (w.memory) {w.drop(w.memory);w={};}
        }
        assert(!caller.live && !caller.wired);
        caller={};free(mem);
        puts("PASS chained images: windows, reuse, failures in every position, changing sources, comparison");
        puts("PASS images in place: malformed plans, wiring and mapping failures, private stage, rescue");
    }
    assert(!heap.live && heap.taken);
    {
        // The stack gauge on memory of the test: 12000 bytes below SP.
        alignas(16) static uint64_t stack[StackGauge::size/8];
        const uintptr_t base=uintptr_t(stack),sp=base+12000;
        StackGauge g;
        assert(!g.low() && !g.arm(sp,2047) && !g.arm(sp,StackGauge::size) && !g.arm(sp+8,12000) && !g.low());
        stack[12000/8]=stack[12000/8-1]=7;
        assert(g.arm(sp,12000) && g.entry==12000 && g.bottom==base && g.low()==12000-StackGauge::skip);
        assert(stack[StackGauge::floor/8-1]==0 && stack[StackGauge::floor/8]==StackGauge::fill &&
               stack[12000/8-1]==7 && stack[(12000-StackGauge::skip)/8-1]==StackGauge::fill);
        stack[5000/8]=1;
        assert(g.low()==5000);
        stack[3000/8]=0;stack[5000/8]=StackGauge::fill;
        assert(g.low()==3000);
        stack[StackGauge::floor/8]=0;
        assert(g.low()==StackGauge::floor);
        assert(StackGauge::least(0,0)==0 && StackGauge::least(0,9)==9 && StackGauge::least(9,0)==9 &&
               StackGauge::least(4,9)==4 && StackGauge::least(9,4)==4);
        unsigned least=0;
        Broker::least(least,0);assert(!least);
        Broker::least(least,900);Broker::least(least,1200);Broker::least(least,0);assert(least==900);
        Broker::least(least,640);assert(least==640);
        assert(!armStack(g) && !traceData.callerStack);
        puts("PASS stack gauge: bounds, deepest write, least of several");
    }
    assert(!ws.client.clientClose() && ws.transfer(1,src,dst)==kIOReturnNotReady);
    puts("PASS client lifetime, denied opens, malformed and short I/O, CPU fallback and late replies");
}
