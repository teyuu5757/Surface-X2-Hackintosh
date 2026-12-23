// SPDX-License-Identifier: MIT
#include <cassert>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include "../Dma.h"
#include "../Stream.h"

static M5Domain domain;
static uint64_t tables[M5Domain::tables * 512];
static constexpr uint64_t ram=0x8c0004000, table=ram+0x100000, size=12ull<<30;
static unsigned registers[0x100000/4],original[0x100000/4];
static unsigned writes,block;
static bool halt=true;

struct Fixture {
    bool halted() const { return halt; }
    void pause() {}
    unsigned read(unsigned n) const
    {
        assert(n<0x100000/4);
        return registers[n];
    }
    void write(unsigned n,unsigned v)
    {
        // No global operations. Slot 3 is the only permitted route. Bank
        // 110 is busy, bank 109 is free, and the firmware shares bank 3.
        assert(n==0x1000/4+109 || n==0x1800/4+109 || n==0xc00/4+3 ||
               (n>=237*1024 && n<238*1024));
        writes++;
        if (n!=block) registers[n]=v;
    }
};
using Stream=M5Stream<Fixture>;

static M5Report sample()
{
    memset(registers,0,sizeof(registers));
    M5Report s={};
    s.host=0xa600000; s.sid=0x1420; s.cap=0x1200030;
    s.hcs=0x02000340; s.hcc=0x0118ffc5; s.page=1; s.sts=0x11;
    s.connected=2; s.ports=2; s.runtime=0x1000; s.portsc[1]=0x02021603;
    registers[0]=0x250406;
    registers[8]=0x7c017eba; registers[9]=0x6000006f; registers[10]=0x5222;
    for (unsigned i=0; i<5; ++i) {
        registers[512+i]=i==3 ? 0x80001420 : 0x80001800+i;
        registers[768+i]=0x03000003;
    }
    registers[512+183]=0x80001880;
    registers[768+183]=110;
    assert(m5_scan(&s,registers,4096) && m5_storage_route(s));
    memcpy(original,registers,sizeof(original));
    writes=block=0;
    halt=true;
    return s;
}

static void routes()
{
    M5Report s=sample();
    Stream good{};
    registers[237*1024]=0x60;
    assert(good.activate(s,table) && good.bank==109);
    assert(good.step==0x30 && good.ctl==0x60 && good.used==1);
    assert(registers[768+3]==0x0300006d);
    assert(!good.activate(s,table));
    for (unsigned i=0; i<186; ++i) {
        assert(registers[512+i]==original[512+i]);
        if (i!=3) assert(registers[768+i]==original[768+i]);
    }
    assert(!memcmp(registers+131*1024,original+131*1024,4096));
    for (unsigned f=0; f<11; ++f) {
        Stream rejected{};
        s=sample();
        if (f==0) halt=false;
        if (f==1) s.smr|=1u<<16;
        if (f==2) s.cmd=1;
        if (f==3) registers[768+3]=1;
        if (f==4) registers[512+140]=s.smr;
        if (f==5) s.cr0=0;
        if (f==6) for (unsigned i=1;i<=110;i++) registers[(128+i)*1024]=1;
        if (f==7) s.hcs=0;
        if (f==8) s.slot=184;
        if (f==9) for (unsigned i=1;i<=110;i++) registers[(128+i)*1024+8]=0x8000;
        if (f==10) for (unsigned i=1;i<=110;i++) registers[(128+i)*1024+0x58/4]=2;
        assert(!rejected.activate(s,table) && !writes);
        if (f==6 || f>=9) assert(rejected.step==2 && rejected.used==2 &&
            rejected.enabled+rejected.tables+rejected.faults==108);
    }
    for (unsigned i=0; i<4; ++i) {
        s=sample();
        Stream failed{};
        if (i==0) block=0x1000/4+109;
        if (i==1) block=237*1024;
        if (i==2) block=768+3;
        if (i==3) registers[237*1024+0x7f4/4]=1;
        registers[237*1024]=0x60;
        assert(!failed.activate(s,table));
        assert(registers[768+3]==s.s2cr && registers[237*1024]==0x60);
        assert(!registers[237*1024+0x20/4] && !registers[237*1024+0x24/4]);
    }
}

static void mapping()
{
    assert(!domain.init(tables,table+1,ram,size));
    assert(!domain.init(tables,ram+size-4096,ram,size));
    assert(domain.init(tables,table,ram,size));
    assert(!tables[0] && tables[1]==table+4099 && !tables[2]);
    auto scatter=[](unsigned j){return ram+0x200000ull+8192*j;};
    uint64_t a=domain.map(128,262144,64,64,true,scatter);
    assert(a==domain.start+128);
    for (unsigned j=0;j<65;++j) assert(domain.translate(domain.start+j*4096)==scatter(j));
    assert(domain.translate(a+262143)==scatter(64)+127);
    assert(!domain.unmap(a+1,262144) && !domain.unmap(a,1));
    uint64_t b=domain.map(0,4096,65536,32,false,scatter);
    assert(b>a+262144 && !(b&65535) && (tables[1024+((b-domain.start)>>12)]&128));
    assert(domain.unmap(a,262144) && !domain.translate(a) && domain.translate(b)==scatter(0));
    assert(!domain.unmap(a,262144) && domain.unmap(b,4096));
    for (uint64_t bad: {ram-4096,ram+size,ram+1,table,table+(domain.tables-1)*4096}) {
        assert(!domain.map(0,8192,4,32,true,[&](unsigned j){return j?bad:ram;}));
        assert(!domain.translate(a));
    }
    assert(!domain.map(1,1,64,32,false,scatter));
    assert(!domain.map(0,~0ull,4,32,true,scatter));
    assert(!domain.map(0,4096,4,30,true,scatter));
    a=domain.map(0,domain.end-domain.start,0,32,true,scatter);
    assert(a==domain.start && !domain.map(0,1,1,32,true,scatter));
    assert(domain.unmap(a,domain.end-domain.start));
    assert(!domain.translate(domain.end) && !domain.translate(domain.start-1));
}
int main() { routes(); mapping(); }
