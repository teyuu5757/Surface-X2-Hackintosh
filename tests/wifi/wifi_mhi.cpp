// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include <cassert>
#include <cstring>
#include <cstdint>
#include <vector>
#include "../../platform/handoff/WifiRam.h"
#include "../../drivers/wifi/WifiMhi.h"

struct Boot {
    uint64_t origin=1u<<30;
    unsigned tick=0,until=0,off=0x100,env=0,sys=0;
    bool link=true, backed=true;
    uint64_t damage=0;
    bool mapped(uint64_t bus,uint64_t len) const {
        return backed && M6WifiPayload(bus,len,origin,128<<20);
    }
    std::vector<uint8_t> memory,firmware;
    std::vector<uint64_t> cleaned;
    Boot():memory(10<<20),firmware(M6Mhi::bytes) {
        for (unsigned i=0;i<firmware.size();++i) firmware[i]=uint8_t(i*19+i/3+17);
        memcpy(memory.data()+M6_WIFI_CONTROL_BYTES,firmware.data(),firmware.size());
    }
    uint64_t base() { return origin; }
    uint64_t size() { return 128<<20; }
    uint8_t *address(uint64_t bus) {
        assert(bus>=origin && bus-origin<memory.size());
        return &memory[bus-origin];
    }
    bool matches(uint64_t bus,unsigned offset,unsigned len) {
        assert(bus-origin+len<=memory.size() && offset+len<=firmware.size());
        return !memcmp(address(bus),&firmware[offset],len);
    }
    void cleanData(uint64_t bus,unsigned n) {
        assert(M6WifiPayload(bus,n,base(),size()));
        cleaned.push_back(bus);
        if (damage && bus==damage) {
            address(bus)[0]^=1;
            damage=0;
        }
    }
    unsigned span() { return 2<<20; }
    bool online() { return link; }
    unsigned reg(unsigned o) {
        if (o==0x28) return off;
        if (o==0x38) return tick<until ? 2 : 0;
        if (o==0x48) return sys;
        assert(o==0x100+0x28);
        return env;
    }
    void delay() { ++tick; }
};

int main() {
    Boot io;
    assert(M6Mhi::window(0xf0000000u,128<<20) && !M6Mhi::window(0xf0000001u,128<<20));
    assert(!M6Mhi::window(~uint64_t(0)-(2<<20)+1,32<<20));
    assert(!M6Mhi::window(0xfc000000u,128<<20) && !M6Mhi::window(0,4<<20));
    M6Mhi m{};
    io.until=6;
    assert(m.settle(io)==0 && m.resets==6 && m.polls==9 && m.initial==2 && !m.final);
    io.until=200;
    M6Mhi busy{};
    assert(busy.settle(io)==-110 && busy.polls==101);
    io.until=0; io.off=0xfffffff0;
    assert(M6Mhi{}.settle(io)==-5);
    io.off=0x100; io.link=false;
    assert(M6Mhi{}.settle(io)==-5);
    io.link=true; io.env=3;
    assert(M6Mhi{}.settle(io)==-110);
    io.env=0; io.sys=4;
    assert(M6Mhi{}.settle(io)==-110);
    io.sys=0;
    auto start=io.base()+M6_WIFI_CONTROL_BYTES;
    auto table=io.base()+(9<<20);
    uint64_t entries[24]{};
    auto set=[&]{
        for (unsigned j=0;j<12;++j) {
            entries[2*j]=start+j*M6Mhi::chunk;
            entries[2*j+1]=j<11 ? M6Mhi::chunk : M6Mhi::bytes-11*M6Mhi::chunk;
        }
        memcpy(io.address(table),entries,sizeof(entries));
    };
    set();
    auto first=[&]{return m.sync(io,io.address(start),start,M6Mhi::chunk,false);};
    auto rest=[&]{return m.sync(io,io.address(table),table,sizeof(entries),true);};
    M6Mhi unsafe{};
    assert(unsafe.context(io,io.address(start),start-64,128,0));
    assert(unsafe.context(io,io.address(start),start,65537,0));
    assert(unsafe.context(io,io.address(start),start,128,3));
    io.backed=false;
    assert(unsafe.context(io,io.address(start),start,128,1));
    assert(M6Mhi{}.sync(io,io.address(start),start,M6Mhi::chunk,false));
    assert(io.cleaned.empty());
    io.backed=true;
    for (unsigned i=0;i<3;++i) {
        const auto c=table+4096*(i+1);
        assert(!m.context(io,io.address(c),c,256,i));
    }
    assert(m.contexts==7 && io.cleaned.size()==3);
    io.cleaned.clear();
    // Simulate stale bytes becoming visible only after the cache operation.
    M6Mhi stale{};
    io.damage=start;
    assert(stale.sync(io,io.address(start),start,M6Mhi::chunk,false));
    assert(stale.rejected==M6Mhi::Visibility && !stale.readback && !stale.first);
    io.address(start)[0]^=1;
    io.cleaned.clear();
    assert(!first() && m.first==512 && io.cleaned.size()==2 && io.cleaned[0]==start);
    assert(m.readback==1 && !m.programmed(unsigned(start),0,M6Mhi::chunk) && m.tx==7);
    auto mismatch=m;
    assert(mismatch.programmed(unsigned(start)+64,0,M6Mhi::chunk));
    assert(mismatch.rejected==M6Mhi::Registers && mismatch.tx==5);
    assert(mismatch.programmed(unsigned(start),0,1) && mismatch.tx==3);
    m.feedback(unsigned(start),0,0x1988);
    assert(m.debug==3 && m.detail==0x1988);
    io.cleaned.clear();
    io.damage=table;
    M6Mhi changed{};
    assert(changed.sync(io,io.address(table),table,sizeof(entries),true));
    assert(changed.rejected==M6Mhi::Visibility && !changed.readback);
    set(); io.cleaned.clear();
    assert(!rest() && m.image==12 && m.readback==3 && io.cleaned.size()==26 && io.cleaned.back()==table);
    for (unsigned i=0;i<12;++i) assert(io.cleaned[i]==entries[i*2]);
    io.cleaned.clear();
    assert(m.sync(io,io.address(start),start-64,M6Mhi::chunk,false));
    assert(m.sync(io,io.address(start),start+64,M6Mhi::chunk,false));
    assert(m.sync(io,io.address(start),start,M6Mhi::chunk-1,false));
    assert(m.sync(io,io.address(table),table,~0ULL,true));
    io.address(start)[3]^=1; assert(first()); io.address(start)[3]^=1;
    io.address(start)[M6Mhi::bytes-1]^=1; assert(rest()); io.address(start)[M6Mhi::bytes-1]^=1;
    for (uint64_t bad : {start-64,table,start-1,start,io.base()+io.size()}) {
        set(); entries[22]=bad; memcpy(io.address(table),entries,sizeof(entries));
        assert(rest());
    }
    set(); ++entries[23]; memcpy(io.address(table),entries,sizeof(entries));
    assert(rest() && io.cleaned.empty());
    M6Mhi trace{};
    trace.mark(M6PowerOn,0,0,0,2,0,0,12);
    trace.mark(M6BhiReply,-5,1,2,4,3,78,31);
    trace.mark(M6Mission,-110,9,9,128,0,0,800);
    assert(trace.failed==M6BhiReply && int(trace.error)==-5 && trace.bhi==3 && trace.bootError==78);
    assert(trace.elapsed==19 && trace.ee==1 && trace.state==2 && trace.pm==4 && (trace.seen&4096));
}
