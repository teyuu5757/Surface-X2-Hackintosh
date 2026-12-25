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
    stats[0]=65536;
    assert(app.call(6,args)==kIOReturnBadArgument);
    uint64_t air[16]{};
    args.scalarInput=air;args.scalarInputCount=16;
    for (unsigned i=0;i<32;i++) air[i/2]|=uint64_t(i+1)<<(32*(i%2));
    assert(!ws.call(22,args) && !app.call(22,args));
    assert(!ws.call(24,args) && !app.call(24,args) && b.routeWS[30]==31 && b.routeApp[1]==2);
    for (unsigned i=0;i<32;i++) assert(b.frontWS[i]==i+1 && b.frontApp[i]==i+1);
    for (unsigned n:{8u,15u,17u,24u,32u}) {
        args.scalarInputCount=n;
        assert(ws.call(22,args)==kIOReturnBadArgument && ws.call(24,args)==kIOReturnBadArgument);
    }
    args.scalarInputCount=16;
    for (unsigned j:{0u,32u}) {
        air[15]=uint64_t(65536)<<j;
        assert(ws.call(22,args)==kIOReturnBadArgument && b.frontWS[0]==1 && b.frontWS[31]==32);
    }
    assert(ws.call(23,args)==kIOReturnBadArgument && !b.stagesWS[0]);
    for (unsigned i=0;i<16;i++) air[i]=i+1;
    assert(!ws.call(23,args) && b.stagesWS[15]==16 && !b.stagesApp[15]);
    --args.scalarInputCount;
    assert(app.call(23,args)==kIOReturnBadArgument);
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
