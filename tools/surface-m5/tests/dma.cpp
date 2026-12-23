// SPDX-License-Identifier: MIT
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <initializer_list>
#include "../Dma.h"
#include "../Stream.h"
#include "../Resume.h"
#include "../Media.h"

static M5Domain domain;
static uint64_t tables[M5Domain::tables * 512];
static constexpr uint64_t ram=0x8c0004000, table=ram+0x100000, size=12ull<<30;
static unsigned registers[0x100000/4],original[0x100000/4];
static unsigned writes,block;
static unsigned target,forceTcr2;
static bool aliasTtbr;
static unsigned clearControl, conflict, initialSync, updates;
static bool halt=true,timeout=false,change=false;

struct Fixture {
    bool halted() const { return halt; }
    void pause() {}
    unsigned read(unsigned n) const
    {
        assert(n<0x100000/4);
        if (timeout && writes && n==237*1024+0x7f4/4) return 1;
        if (change && n==237*1024+8) return ++registers[n];
        return registers[n];
    }
    void write(unsigned n,unsigned v)
    {
        // No global operations. Only slot 3 and the expected bank.
        unsigned cb=(128+target)*1024;
        assert(n==0x1000/4+target || n==0x1800/4+target || n==0xc00/4+3 ||
               (n>=cb && n<cb+1024));
        writes++;
        // Invalidate and sync registers are commands, not retained state.
        if (n==cb+0x618/4) { assert(!v); ++initialSync; return; }
        if (n==cb+0x610/4) { assert(v==128+target); ++updates; return; }
        if (n==cb+0x7f0/4) return;
        if (n==cb && (v&1)) v&=~clearControl;
        // Simulate a second owner changing its VMID during activation.
        if (conflict && n==cb+4 && v==0x38001)
            registers[0x1000/4+2]=conflict;
        if (n==cb+4 && v==0x38001) v|=forceTcr2;
        if (aliasTtbr && n==cb+9 && (v&0xffff)==8) registers[cb+8]^=4096;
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
    target=109;
    clearControl=conflict=initialSync=updates=0;
    forceTcr2=0;
    aliasTtbr=false;
    timeout=change=false;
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
        if (i==3) timeout=true;
        registers[237*1024]=0x60;
        assert(!failed.activate(s,table));
        assert(failed.restored && failed.step==(i==0?0x11:i==1?0x21:i==2?0x22:0x20));
        assert(registers[768+3]==s.s2cr && registers[237*1024]==0x60);
        assert(!registers[237*1024+0x20/4] && !registers[237*1024+0x24/4]);
    }
}

static void disabled()
{
    constexpr unsigned cb=237*1024;
    for (unsigned i=0;i<7;++i) {
        M5Report s=sample();
        Stream st{};
        for (unsigned n=1;n<=109;++n) {
            unsigned b=(128+n)*1024;
            registers[b]=0x3575c306;
            registers[b+8]=0xabcd0000;
            registers[b+9]=0x875000ca;
            registers[b+10]=0x55440000;
            registers[b+11]=0x8250001c;
            registers[b+0x58/4]=0x600; // FORMAT only
            if (i==1) registers[b+11]=0x37000008; // plausible RAM
            if (i==2) registers[b+0x58/4]|=1u<<30;
            if (i==3) registers[b+0x7f4/4]=1;
            if (i==4) registers[b+9]=~0u;
        }
        if (i==5) change=true;
        if (i==6) block=768+3;
        memcpy(original,registers,sizeof(original));
        assert(st.activate(s,table)==(i==0));
        if (i==0) {
            assert(st.step==0x30 && st.bank==109 && !st.fault());
            assert(registers[cb+8]==static_cast<unsigned>(table));
            assert(registers[cb+9]==(st.asid<<16 | 8));
            assert(!registers[cb+10] && registers[cb+11]==st.asid<<16);
        } else if (i==6) {
            assert(st.restored && st.step==0x22);
            assert(!memcmp(registers+cb,original+cb,4096));
            assert(registers[771]==s.s2cr);
        } else assert(!writes);
    }
}

// The v3.1 terminal reported six referenced and 0x68 nonzero-TTBR
// banks. It did not report the TTBR contents. Replay both possibilities
// using synthetic values: preserve real RAM, admit only an unused bank.
static void v31_counts()
{
    for (unsigned candidate=0;candidate<2;++candidate) {
        M5Report s=sample();
        for (unsigned i=0;i<4;++i) {
            registers[512+5+i]=0x80001900+i;
            registers[768+5+i]=4+i;
        }
        for (unsigned i=0;i<7;++i) {
            registers[512+9+i]=0x80001a00+i;
            registers[768+9+i]=4;
        }
        assert(m5_scan(&s,registers,4096) && s.valid==17 && s.shared==4);
        unsigned used=0, nonzero=0;
        for (unsigned i=1;i<=110;++i) {
            unsigned b=(128+i)*1024;
            if (i==110 || (i>=3 && i<=7)) { ++used; continue; }
            registers[b]=0x3575c306;
            registers[b+8]=0x40000000;
            registers[b+9]=(candidate && i==109) ? 0x70 : 8;
            registers[b+10]=0x18000000;
            registers[b+11]=(candidate && i==109) ? 0x80 : 9;
            ++nonzero;
        }
        assert(used==6 && nonzero==0x68);
        memcpy(original,registers,sizeof(original));
        Stream st{};
        assert(st.activate(s,table)==bool(candidate));
        if (candidate) {
            assert(st.bank==109 && st.step==0x30 && registers[771]==0x0300006d);
        } else {
            assert(st.step==2 && st.tables==0x68 && st.used==6 && writes==0);
        }
        assert(!memcmp(registers+131*1024,original+131*1024,4096));
        for (unsigned i=0;i<186;++i) {
            assert(registers[512+i]==original[512+i]);
            if (i!=3) assert(registers[768+i]==original[768+i]);
        }
    }
}

static void rollback()
{
    constexpr unsigned b=237*1024;
    const unsigned targets[]={0x1800/4+109,0x1000/4+109,b+14,b+15,b+4,b+12,b+8,b+9,b+10,b+11};
    for (unsigned i=0;i<10;++i) {
        M5Report s=sample();
        for (unsigned n:targets) registers[n]=0x10000070;
        registers[b]=0x3575c306;
        memcpy(original,registers,sizeof(original));
        block=targets[i];
        Stream st{};
        assert(!st.activate(s,table) && st.step==0x10+i && st.restored==1);
        assert(!memcmp(registers,original,sizeof(original)));
    }
}

static void v32_readback()
{
    static_assert(Stream::tcrValue==0x809c351c && Stream::tcr2Value==0x38001);
    for (unsigned i=0;i<7;++i) {
        M5Report s=sample();
        target=106;
        unsigned b=(128+target)*1024;
        registers[512+5]=0x80001900;
        registers[768+5]=109;
        registers[512+6]=0x80001901;
        registers[768+6]=108;
        registers[(128+107)*1024+8]=0x1000;
        registers[b]=0x25b56112;
        registers[b+4]=0x20060;
        forceTcr2=0x60;
        clearControl=0x1000;
        if (i==1) forceTcr2|=0x10; // AS
        if (i==2) forceTcr2|=2; // PASize
        if (i==3) forceTcr2=0x20; // not the observed pair
        if (i==4) block=b+12;
        if (i==5) aliasTtbr=true;
        if (i==6) block=768+3;
        memcpy(original,registers,sizeof(original));
        Stream st{};
        assert(st.activate(s,table)==(i==0));
        assert(st.used==3 && st.tables==1 && st.bank==106 && st.ctl==0x25b56112);
        if (!i) {
            assert(st.tcr2==0x38061 && st.step==0x30 && registers[771]==0x0300006a);
            assert(registers[b+12]==0x809c351c && registers[b+9]==0xea0008);
            assert(registers[b]==0x27);
        } else {
            assert(st.step==(i<4?0x14:i==4?0x15:i==5?0x46:0x22));
            assert(st.restored==1 && !memcmp(registers,original,sizeof(original)));
        }
    }
    M5Report s=sample();
    for (unsigned i=0;i<32;++i) {
        unsigned wrong=0x38001^(1u<<i);
        assert(!Stream::compatible(s,4,0x38001,wrong));
        assert(!Stream::compatible(s,5,0x38001,0x38061));
    }
    s.id2=0x5f22;
    assert(!Stream::compatible(s,4,0x38001,0x38061));
}

static void v33_control()
{
    constexpr unsigned b=237*1024;
    for (unsigned mask : {0x1000u, 1u, 2u, 4u, 32u}) {
        M5Report s=sample();
        forceTcr2=0x60;
        clearControl=mask;
        registers[0x1000/4+3]=0x1f3fe;
        registers[0x1000/4+10]=0x1f3fd;
        Stream st{};
        bool ok=mask==0x1000;
        assert(st.activate(s,table)==ok);
        assert(st.vmid==0xfc && initialSync==1 && !updates);
        if (ok) {
            assert(st.step==0x30 && registers[b]==0x27 && st.sync());
            assert(registers[0x1000/4+109]==0x1f3fc && updates==1);
            registers[0x1000/4+109]=0;
            assert(!st.sync() && updates==1);
        } else {
            assert(st.step==0x21 && st.restored && registers[771]==s.s2cr);
        }
    }
    M5Report s=sample();
    conflict=0xfe;
    Stream st{};
    assert(!st.activate(s,table) && st.step==0x20 && st.restored);
    assert(!initialSync && registers[771]==s.s2cr && !registers[b]);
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
// Exercise the disk verifier through the same bank-selection and mapping
// code as URS0. The memory-backed registers and transfer below are a model.
// A separate QEMU run supplies the real xHCI, SCSI and PID 1 code paths.
struct Replay {
    Stream stream{};
    FILE *disk=nullptr;
    unsigned transfers=0, lastSector=0;
    static int read(void *arg, unsigned lba, unsigned char *buffer)
    {
        auto *self=static_cast<Replay *>(arg);
        auto &st=self->stream;
        self->lastSector=lba;
        assert(++self->transfers<256 && lba<32768+1048576);
        assert(st.step==0x30 && registers[771]==0x0300006a && registers[st.cb]==0x27);
        constexpr uint64_t pa=ram+0x500000;
        uint64_t a=domain.map(0,512,64,32,true,[](unsigned index) {
            assert(index==0);
            return pa;
        });
        assert(a && st.sync() && !st.fault() && domain.translate(a)==pa);
        assert(domain.translate(a+511)==pa+511 && !domain.translate(a+4096));
        int ok=std::fseek(self->disk,512L*lba,SEEK_SET)==0 && std::fread(buffer,1,512,self->disk)==512;
        assert(domain.unmap(a,512) && st.sync() && !domain.translate(a));
        return ok;
    }
    bool run(const char *path)
    {
        M5Report s=sample();
        target=106;
        registers[517]=0x80001900;
        registers[773]=109;
        registers[518]=0x80001901;
        registers[774]=108;
        registers[(128+107)*1024+8]=0x1000;
        registers[(128+106)*1024]=0x25b56112;
        forceTcr2=0x60;
        clearControl=0x1000;
        assert(domain.init(tables,table,ram,size));
        assert(stream.activate(s,table) && stream.vmid && stream.bank==106);
        disk=std::fopen(path,"rb");
        if (!disk) return false;
        M5Reader reader{};
        reader.read=read;
        reader.ctx=this;
        bool ok=m5verify(&reader);
        std::fclose(disk);
        assert(updates==2*transfers && initialSync==1);
        assert(!memcmp(registers+131*1024,original+131*1024,4096));
        for (unsigned j=1024;j<M5Domain::tables*512;++j) assert(!tables[j]);
        if (ok) std::printf("PASS modeled URS0, %u sectors, 8192 bytes, no live mappings, lastLBA=%#x\n",
                            transfers,lastSector);
        return ok;
    }
};

struct PortFixture {
    unsigned cmd=0x40d, sts=0x18, sc=0x0e001663, issued=0;
    bool ours=true, unplug=false;
    unsigned read(unsigned offset) const {
        if (offset==M5Resume::command) return cmd;
        if (offset==M5Resume::status) return sts;
        assert(offset==M5Resume::port);
        return sc;
    }
    bool owned() {
        if (unplug) sc=0x2a0;
        return ours;
    }
    void write(unsigned offset,unsigned value) {
        assert(offset==0x440 && value==0x0e010200);
        ++issued;
    }
};

static void v34_resume()
{
    PortFixture io;
    M5Resume w;
    for (int i=0;i<4;i++) w.poll(io);
    assert(!io.issued);
    w.poll(io);
    assert(io.issued==1 && w.attempts==1 && !w.resumed && w.states==8);
    io.sc=0x0e001603; // v3.5 final PORTSC, U0 with PLC already acknowledged
    for (int i=0;i<10;i++) w.poll(io);
    assert(w.resumed==1 && w.states==9);
    // PLSmask is a set, not a trace. Sample its other two states in both
    // orders and check that neither triggers another resume.
    for (unsigned pls: {5u,7u,7u,5u}) {
        io.sc=0x0e000200|(pls<<5);
        w.poll(io);
    }
    assert(io.issued==1 && w.resumed==1 && w.states==0xa9);
    io.sc=0x0e401663;
    for (int i=0;i<200;i++) w.poll(io);
    assert(io.issued==1);
    for (unsigned i=0;i<2*M5Resume::limit;i++) w.poll(io);
    assert(io.issued==M5Resume::maxAttempts && w.polls==M5Resume::limit);
    auto refuse=[](PortFixture bad) {
        M5Resume blocked;
        for (unsigned j=0;j<300;j++) blocked.poll(bad);
        assert(!bad.issued && !blocked.resumed);
    };
    PortFixture moved, unplugged;
    moved.ours=false;
    unplugged.unplug=true;
    refuse(moved);
    refuse(unplugged);
    for (unsigned bit: {0,1,7,8,9}) {
        PortFixture bad;
        bad.cmd^=1u<<bit;
        refuse(bad);
    }
    for (unsigned bit: {0,2,8,9,10,11,12}) {
        PortFixture bad;
        bad.sts|=1u<<bit;
        refuse(bad);
    }
    for (unsigned bit: {0,1,2,3,4,9,10,11,12,13,17,19,20,21,23,31}) {
        PortFixture bad;
        bad.sc^=1u<<bit;
        refuse(bad);
    }
    for (unsigned pls=0;pls<16;pls++) {
        if (pls==3) continue;
        PortFixture bad;
        bad.sc=(bad.sc&~0x1e0u)|(pls<<5);
        refuse(bad);
    }
    M5Report r={};
    r.version=M5_REPORT_VERSION; r.stage=5; r.disks=1; r.block=512; r.interrupts=89;
    assert(m5_disk_ready(&r));
    for (unsigned i=0;i<7;i++) {
        auto bad=r;
        if (i==0) bad.block=0;
        if (i==1) bad.disk=~0u;
        if (i==2) bad.disks=2;
        if (i==3) bad.fault=1;
        if (i==4) bad.rejects=1;
        if (i==5) bad.version=2;
        if (i==6) bad.interrupts=0;
        assert(!m5_disk_ready(&bad));
    }
}

int main(int argc, char **argv)
{
    routes(); disabled(); v31_counts(); rollback(); v32_readback(); v33_control(); v34_resume(); mapping();
    if (argc==1) return 0;
    Replay replay;
    return argc==2 && replay.run(argv[1]) ? 0 : 1;
}
