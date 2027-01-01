// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <initializer_list>
#define M5_PORT 3
#include "../../drivers/usb/Dma.h"
#include "../../drivers/usb/Stream.h"
#include "../../drivers/usb/Resume.h"
#include "../../drivers/storage/Media.h"

static M5Domain domain;
static uint64_t tables[M5Domain::tables * 512];
#ifndef WINDOW_MIB
#define WINDOW_MIB 12288
#endif
static constexpr uint64_t ram=0x8c0004000, table=ram+0x100000, size=uint64_t(WINDOW_MIB)<<20;
static unsigned registers[0x100000/4],original[0x100000/4];
static unsigned writes,block;
static unsigned target,targetRoute,forceTcr2;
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
        // No global operations. Only the selected slot and its bank.
        unsigned cb=(128+target)*1024;
        assert(n==0x1000/4+target || n==0x1800/4+target || n==0xc00/4+targetRoute ||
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
    {
        // 27.3-0.1.6: with nothing in the port it is the same controller, but nothing to start from.
        auto empty=s;
        empty.connected=0; empty.portsc[1]=0x2a0;
        assert(m5_storage_identity(empty) && !m5_storage_route(empty));
        empty.smr^=1; assert(!m5_storage_identity(empty));
        empty=s; empty.cmd=1; assert(!m5_storage_identity(empty));
        // Powered, with its main clock running: as measured on neither port yet, by the bits of gcc-glymur.c.
        assert(m5_powered(0x80222001,1) && m5_powered(0xa0222001,0x221));
        for (unsigned gdsc : {0u,0x222001u,~0u}) assert(!m5_powered(gdsc,1));
        for (unsigned clock : {0u,0x80000000u,0x80000001u,~0u}) assert(!m5_powered(0x80222001,clock));
    }
    memcpy(original,registers,sizeof(original));
    writes=block=0;
    target=109;
    targetRoute=3;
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

static void independent_urs1_route()
{
    constexpr unsigned primaryBank=(128+109)*1024;
    constexpr unsigned inputSlot=4;
    for (bool fail : {false, true}) {
        auto storage=sample();
        // Replace one of the original firmware aliases with an exact URS1 match.
        registers[0x800/4+inputSlot]=0x80001460;
        assert(m5_scan(&storage,registers,4096));
        Stream first{};
        assert(first.activate(storage,table));

        auto input=storage;
        input.host=0x0a800000;
        input.sid=0x1460;
        input.connected=3;
        assert(m5_scan(&input,registers,4096) && m5_urs1_route(input));
        assert(!m5_storage_route(input));
        memcpy(original,registers,sizeof(original));
        writes=0;
        target=108;
        targetRoute=inputSlot;

        const uint64_t secondTable=table+0x100000;
        auto wrong=input;
        wrong.smr|=1u<<16;
        Stream rejected{};
        assert(!rejected.activate(wrong,secondTable,M5Route::Input) && !writes);
        assert(!rejected.activate(storage,secondTable,M5Route::Input) && !writes);
        if (fail) block=0xc00/4+inputSlot;
        Stream second{};
        assert(second.activate(input,secondTable,M5Route::Input)==!fail);
        assert(second.bank==108 && second.vmid!=first.vmid && second.asid!=first.asid);
        if (fail) assert(second.restored);
        assert(registers[0xc00/4+inputSlot]==(fail ? input.s2cr : (0x03000000u|second.bank)));
        assert(!memcmp(registers+primaryBank,original+primaryBank,4096));
        for (unsigned slot=0; slot<storage.groups; ++slot) {
            assert(registers[0x800/4+slot]==original[0x800/4+slot]);
            if (slot!=inputSlot) assert(registers[0xc00/4+slot]==original[0xc00/4+slot]);
        }
    }
}

static void input_phy(const M5Report &input)
{
    struct Host {
        unsigned id=0x33323030u, phy=0x40802540u, mode=0x1000, cmd=0, sts=0x11;
        unsigned writes=0, reads=0, changes=0;
        bool owner=true, stuck=false;
        bool owned() const { return owner; }
        unsigned read(unsigned offset) {
            switch (offset) {
                case 0: return 0x01200030;
                case 0x30: return cmd;
                case 0x34: return sts;
                case 0xc120: return id;
                case 0xc110: return mode;
                case 0xc200: return phy ^ (reads++ ? changes : 0);
                default: assert(false); return 0;
            }
        }
        void write(unsigned offset, unsigned v) {
            assert(offset==0xc200 && v==(phy & ~0x140u) && owner && !cmd);
            ++writes;
            if (!stuck) phy=v;
        }
    };
    M5InputPhy config;
    for (unsigned id : {0x33323030u,0x33313130u}) {
        Host good;
        good.id=id;
        assert(config.prepare(input, good)==M5InputPhy::Applied && good.writes==1);
        assert(good.phy==0x40802400);
        assert(config.prepare(input, good)==M5InputPhy::AlreadyAwake && good.writes==1);
    }
    auto refuse = [&](Host h) {
        assert(config.prepare(input,h)==M5InputPhy::Skipped && !h.writes);
    };
    Host bad;
    bad.id=~0u; refuse(bad);
    bad={}; bad.mode=0x3000; refuse(bad);
    bad={}; bad.mode=0x1800; refuse(bad);
    bad={}; bad.phy|=0x80000000u; refuse(bad);
    bad={}; bad.cmd=1; refuse(bad);
    bad={}; bad.sts=0x1019; refuse(bad);
    bad={}; bad.owner=false; refuse(bad);
    bad={}; bad.changes=1; refuse(bad);
    bad={}; bad.stuck=true;
    assert(config.prepare(input,bad)==M5InputPhy::Unconfirmed && bad.writes==1);
    Host clean;
    auto other=input;
    other.host=0x0a600000;
    assert(config.prepare(other,clean)==M5InputPhy::Skipped && !clean.reads && !clean.writes);
    other=input; other.connected=2;
    assert(config.prepare(other,clean)==M5InputPhy::Skipped && !clean.reads && !clean.writes);
}

static void urs1_reset()
{
    auto input = sample();
    input.host = 0x0a800000;
    input.sid = 0x1460;
    input.connected = 1;
    input.sts = 0x1019;
    registers[0x800/4+4] = 0x80001460;
    assert(m5_scan(&input, registers, 4096) && m5_urs1_identity(input));
    assert(!m5_urs1_route(input));

    struct Host {
        unsigned cmd = 0, sts = 0x1019;
        unsigned resets = 0, waits = 0;
        bool stuck = false;
        unsigned command() const { return cmd; }
        unsigned status() const { return sts; }
        void resetHost()
        {
            assert(!cmd && (sts & m5StatusMask) == (m5Halted | m5ControllerError));
            ++resets;
            cmd = 2;
        }
        void waitForReset()
        {
            if (++waits == 2) { cmd = 0; sts = m5Halted | m5NotReady; }
            if (waits == 3 && !stuck) sts = m5Halted;
        }
    };

    Host host;
    auto wrong = input;
    wrong.slot = 3;
    assert(!m5_reset_urs1(wrong, host) && !host.resets);
    host.sts |= m5NotReady;
    assert(!m5_reset_urs1(input, host) && !host.resets);
    host = {};
    assert(m5_reset_urs1(input, host) && host.resets == 1 && host.waits == 3);
    input.sts = host.status();
    assert(m5_urs1_route(input));
    input_phy(input);
    assert(!m5_reset_urs1(input, host) && host.resets == 1);

    input.sts = 0x1019;
    Host timedOut;
    timedOut.stuck = true;
    assert(!m5_reset_urs1(input, timedOut) && timedOut.resets == 1 && timedOut.waits == 1000);
}

// The lower socket's controller, left halted with an error by the firmware because something was plugged in at the start (USBSTS 1019): the record of
// 27.3-0.9.43, word for word. It is reset once and is then as it has to be; nothing else is.
static void lower_recovery()
{
    struct Host {
        unsigned cmd = 0, sts = 0x1019, resets = 0;
        unsigned command() const { return cmd; }
        unsigned status() const { return sts; }
        void resetHost() { ++resets; cmd = 2; }
        void waitForReset() { cmd = 0; sts = m5Halted | 0x10; }
    };
    M5Report s = sample();
    assert(m5_scan(&s, registers, 4096) && m5_storage_identity(s) && m5_urs0_identity(s));
    s.sts = 0x1019;
    s.connected = 1;
    s.portsc[0] = 0x020206e1;
    s.portsc[1] = 0x020002a0;
    assert(!m5_storage_identity(s) && !m5_storage_route(s) && m5_urs0_identity(s));
    for (unsigned what = 0; what < 5; ++what) {
        auto other = s;
        Host io;
        if (what == 0) other.slot = 4;
        if (what == 1) other.cmd = 1;
        if (what == 2) io.cmd = 1;                                      // it runs meanwhile
        if (what == 3) other.sts = io.sts = 0x1000;                     // not halted
        if (what == 4) other.sts = io.sts = 1;                          // nothing wrong with it
        assert(!m5_reset_urs0(other, io) && !io.resets);
    }
    Host io;
    assert(!m5_reset_urs1(s, io) && !io.resets);
    assert(m5_reset_urs0(s, io) && io.resets == 1);
    s.sts = io.status();
    assert(m5_storage_identity(s) && !m5_reset_urs0(s, io) && io.resets == 1);
    s.connected = 0;                                                    // gone again meanwhile: the same
    s.sts = 0x1019;
    Host empty;
    assert(m5_reset_urs0(s, empty));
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
    assert(M5Domain::window(ram,size) && !M5Domain::window(ram+1,size) && !M5Domain::window(ram,size+4096) && !M5Domain::window(0,size) && !M5Domain::window(ram,0));
    assert(!M5Domain::window(ram,(1ull<<36)-ram+(1ull<<20)) && !M5Domain::window(1ull<<36,size));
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

static void composite_input()
{
    assert(m5_input_enabled(6, true, true, 0));
    assert(m5_input_enabled(4, false, false, 1));
    assert(!m5_input_enabled(6, false, true, 1));
    assert(!m5_input_enabled(6, true, false, 0));
    assert(!m5_input_enabled(4, true, true, 1));
    assert(!m5_input_enabled(4, false, true, 1));
    assert(!m5_input_enabled(4, false, false, 0));
    assert(!m5_input_enabled(4, false, false, 2));
    assert(!m5_input_enabled(5, true, true, 0));
    M5InputTest state{};
    M5InputSample sample{47, 0, M5_IDLE};
    assert(m5_input_step(&state, 3, &sample) == M5_ATTACHED);
    sample.stamp = 1;
    sample.action = M5_FIRST;
    assert(m5_input_step(&state, 3, &sample) == M5_STARTED);
    sample.stamp = 2;
    sample.action = M5_SECOND;
    assert(m5_input_step(&state, 3, &sample) == M5_COMPLETE);
    assert(m5_input_step(&state, 0, &sample) == M5_IDLE);
}

struct USB2PortFixture {
    unsigned sc = 0x0e000e63, cmd = 1, sts = 0x18;
    unsigned requests = 0, completions = 0;
    bool routed = true, inputReady = false;
    uint64_t time = 0, started = 0;

    unsigned read(unsigned offset) const
    {
        if (offset == M5Resume::command) return cmd;
        if (offset == M5Resume::status) return sts;
        assert(offset == M5USB2Resume::port);
        return sc;
    }
    bool owned() const { return routed; }
    bool enumerated() const { return inputReady; }
    void clearInputs() { inputReady = false; }
    uint64_t now() const { return time; }
    void write(unsigned offset, unsigned value)
    {
        assert(offset == M5USB2Resume::port && routed);
        assert((value & ~M5USB2Resume::linkMask) == ((sc & M5USB2Resume::preserve) | M5USB2Resume::linkStrobe));
        const unsigned link = (value & M5USB2Resume::linkMask) >> 5;
        if (link == M5USB2Resume::resume) {
            assert((sc & M5USB2Resume::linkMask) == (M5USB2Resume::u3 << 5));
            ++requests;
            time += 2 * M5USB2Resume::ms; // A slow MMIO write must not shorten signaling.
            started = time;
            sc = (sc & ~M5USB2Resume::linkMask) | (link << 5);
        } else {
            assert(link == M5USB2Resume::u0 && time - started >= 20 * M5USB2Resume::ms);
            assert((sc & M5USB2Resume::linkMask) == (M5USB2Resume::resume << 5));
            ++completions;
        }
    }
};

static void usb2_startup()
{
    // One composite mouse exposes a boot pointer and two boot keyboards.
    const unsigned mouse = m5_input_port(0x02120000, 2, 2);
    const unsigned extra = m5_input_port(0x02120000, 6, 1);
    const unsigned keyboard = m5_input_port(0x02140000, 6, 1);
    assert(mouse && keyboard && extra && !m5_input_pair(mouse | extra | extra));
    assert(!m5_input_pair(keyboard | extra) && !m5_input_pair(mouse));
    assert(m5_input_pair(mouse | keyboard) && m5_input_pair(mouse | extra | keyboard));
    assert(!m5_input_port(0x01120000, 6, 1) && !m5_input_port(0x02100000, 6, 1));
    assert(!m5_input_port(0x02121000, 2, 2) && !m5_input_port(0x02120000, 6, 2));
}

// Both cold attach and replug reached this U0 snapshot on the 2076.
// PEC is a latched error indication. It must never authorize a port write.
static void captured_usb2_resume()
{
    constexpr auto ms = M5USB2Resume::ms;
    USB2PortFixture settle;
    auto sleep = [&] {
        settle.time += ms;
        // A short return to U3 must restart the recovery interval.
        settle.sc = settle.time == 9 * ms ? 0x0e000e63 : 0x0e440e03;
    };
    assert(M5USB2Resume::settle(settle, sleep));
    assert(settle.time == 20 * ms && !settle.requests);
    settle.sc = 0x0e000e63;
    unsigned loops = 0;
    assert(!M5USB2Resume::settle(settle, [&] { ++loops; }));
    assert(loops == 100 && !settle.requests);
    settle.routed = false;
    assert(!M5USB2Resume::settle(settle, [] { assert(false); }));
    for (unsigned initial : {0x0e000ee3u, 0x0e000e03u}) {
        USB2PortFixture io;
        M5USB2Resume wake;
        io.sc = initial;
        wake.poll(io);
        io.sc = 0x0e000e03;
        wake.poll(io);
        io.sc = 0x0e000e63;
        for (int i=0; i<5; i++) { io.time += ms; wake.poll(io); }
        io.time = io.started + 20 * ms;
        wake.poll(io);
        assert(io.requests == 1 && io.completions == 1);
        io.sc = 0x0e440e03;
        io.time += ms;
        wake.poll(io);
        assert(wake.states == (initial == 0x0e000ee3u ? 0x8089u : 0x8009u));
        assert(wake.phase != M5USB2Resume::Phase::Done && wake.resumed == 1);
        io.sc = 0x0e440e63;
        io.time += 300 * ms;
        for (int i=0; i<12; i++) wake.poll(io);
        assert(io.requests == 1 && io.completions == 1);
        io.sc = 0x0e000e63;
        for (int i=0; i<5; i++) wake.poll(io);
        assert(io.requests == 2);
    }
}

static void usb2_resume()
{
    constexpr auto ms = M5USB2Resume::ms;
    USB2PortFixture io;
    M5USB2Resume wake;
    for (unsigned i=0; i<5; ++i) {
        io.time = i * ms;
        wake.poll(io);
        assert(io.requests == (i==4 ? 1u : 0u));
    }
    io.time = io.started + 20 * ms - 1;
    io.inputReady = true;
    wake.poll(io);
    assert(io.completions == 0);
    io.time += 1;
    wake.poll(io);
    assert(io.completions == 1 && wake.resumed == 0);
    io.sc = 0x0e400e03; // U0 with Port Link Change still pending.
    wake.poll(io);
    assert(wake.resumed == 1);
    io.sc = 0x0e000e63;
    io.time += 1000 * ms;
    for (unsigned i=0; i<12; ++i) wake.poll(io);
    assert(io.requests == 1 && io.completions == 1);

    auto refuse = [](USB2PortFixture fixture) {
        M5USB2Resume guard;
        for (unsigned i=0; i<20; ++i) {
            fixture.time = i * ms;
            guard.poll(fixture);
        }
        assert(fixture.requests == 0 && fixture.completions == 0);
    };
    USB2PortFixture bad;
    bad.routed = false;
    refuse(bad);
    bad = {};
    bad.sts |= 1u << 12;
    refuse(bad);
    bad = {};
    bad.sc = 0x0e001663; // URS0 SuperSpeed photo.
    refuse(bad);
    bad = {};
    bad.sc |= 1u << 17; // connect status changed
    refuse(bad);
    bad = {};
    bad.sc = (bad.sc & ~M5USB2Resume::linkMask) | (M5USB2Resume::resume << 5);
    refuse(bad); // The native driver is already doing its own resume.

    USB2PortFixture lost;
    M5USB2Resume disconnected;
    for (unsigned i=0; i<5; ++i) disconnected.poll(lost);
    assert(lost.requests == 1);
    lost.sc &= ~1u;
    lost.time = lost.started + 25 * ms;
    disconnected.poll(lost);
    assert(lost.completions == 0);

    USB2PortFixture stalled;
    M5USB2Resume bounded;
    for (unsigned i=0; i<1200; ++i) {
        stalled.time += ms;
        bounded.poll(stalled);
        if (stalled.requests == stalled.completions) stalled.sc = 0x0e000e63;
    }
    assert(stalled.requests == M5USB2Resume::maxAttempts &&
           stalled.completions == stalled.requests && bounded.resumed == 0);

    USB2PortFixture hotplug;
    M5USB2Resume expired;
    hotplug.sc = 0x0e0002a0;
    expired.poll(hotplug);
    hotplug.sc = 0x0e000e63;
    hotplug.time = 10001 * ms;
    for (unsigned i=0; i<10; ++i) expired.poll(hotplug);
    assert(hotplug.requests == 0);

    // A single disconnect sample or a lingering U3 cannot renew the budget.
    hotplug.inputReady = true;
    auto sample = [&](unsigned sc) {
        hotplug.time += 50 * ms;
        hotplug.sc = sc;
        expired.watchAttach(hotplug);
    };
    sample(0x0e0002a0);
    sample(0x0e000e63);
    assert(hotplug.inputReady && expired.phase == M5USB2Resume::Phase::Done);
    sample(0x0e0002a0);
    expired.watchAttach(hotplug);
    assert(hotplug.inputReady);
    sample(0x0e0002a0);
    assert(!hotplug.inputReady);
    sample(0x0e001663);
    hotplug.routed = false;
    sample(0x0e000e63);
    assert(expired.phase == M5USB2Resume::Phase::Done);
    hotplug.routed = true;
    sample(0x0e000e63);
    assert(expired.phase == M5USB2Resume::Phase::Observing);
    for (unsigned i=0; i<5; ++i) expired.poll(hotplug);
    assert(hotplug.requests == 1);
}

// 27.3-1.0.1: memory beside the window only once it is macOS's, and the table that the device walks never, wherever it lies.
static void besideTheWindow()
{
    static constexpr uint64_t ours=0x880010000ull, low=0x95000000ull;
    assert(domain.init(tables,table,ram,size));
    const auto at=[](uint64_t pa) { return domain.map(0,4096,4096,0,true,[&](unsigned) { return pa; }); };
    assert(!at(ours) && !at(low) && !at(0) && at(ram+0x40000000));
    assert(domain.init(tables,table,ram,size));
    domain.beside=[](uint64_t pa) { return pa==ours || pa==low; };
    const uint64_t a=at(ours), b=at(low);
    assert(a && b && domain.translate(a+5)==ours+5 && domain.translate(b)==low);
    assert(!at(ours+4096) && !at(low-4096) && !at(ours+8) && !at(0) && !at(table) && !at(table+4096) && at(ram));
    // A transfer with one page that is nobody's leaves nothing behind.
    assert(!domain.map(0,8192,4096,0,true,[](unsigned i) { return i ? low+4096 : ours; }));
    assert(domain.unmap(a,4096) && domain.unmap(b,4096) && !domain.translate(a));
    domain.beside=nullptr;
}

int main(int argc, char **argv)
{
    lower_recovery();
    routes(); disabled(); independent_urs1_route(); urs1_reset(); v31_counts(); rollback(); v32_readback();
    v33_control(); v34_resume(); usb2_startup(); captured_usb2_resume(); usb2_resume(); mapping(); besideTheWindow(); composite_input();
    if (argc==1) return 0;
    Replay replay;
    return argc==2 && replay.run(argv[1]) ? 0 : 1;
}
