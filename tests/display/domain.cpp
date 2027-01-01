// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Mock of the measured M5 APPS registers. No writes exposed to the driver.
// Its tables are shown as platform/handoff/ProbeKernel.h does it: where the loader's map allows it, by the same M6CheckRam(), and not in macOS's own memory.
#include "../../drivers/display/DisplayDomain.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace m7;
struct Apps {
    unsigned regs[0x100000/4]{};
    uint64_t s2[512]{},root[512]{},low[512]{},high[512]{};
    unsigned &reg(unsigned off) { assert(off<sizeof(regs) && off%4==0);return regs[off/4]; }
    unsigned readMMU(unsigned off) {return reg(off);}
    static constexpr uint64_t kernel=0x200000000ULL,span=0x200000000ULL;
    M6Ram ram{};
    unsigned looks=0,refusedLook=0,refused=0;       // the kernel has no place for the window: the so many-th look; and how often the map said no
    void map(unsigned kind,uint64_t at,uint64_t bytes) {
        ram.finalAttributes[ram.finalCount]=0xf;ram.finalMap[ram.finalCount++]={at,bytes,kind,0};
        if (kind==M6BootData) ram.runs[ram.count++]={at,bytes,kind,M6RamRW};
    }
    Apps() {
        ram.magic=M6_RAM_MAGIC;ram.sealed=1;ram.pool=0x98000000;ram.bytes=128u<<20;
        map(M6BootData,0x82000000,0x4000);          // the firmware's tables
        map(0,0x82004000,0x4000);                   // reserved: for whom, the map does not say
        map(M6BootData,0x98000000,128u<<20);
    }
    const uint64_t *view(uint64_t pa,unsigned bytes,unsigned level) {
        if (level>=8 || ++looks==refusedLook) return nullptr;
        if (M6CheckRam(&ram,pa,bytes,kernel,span,false).reason) {++refused;return nullptr;}
        if (pa==0x82003000) {assert(level==5 && (bytes==32 || bytes==4096));return s2;}
        assert(bytes==4096 && level<=3);
        return pa==0x82000000 ? root : pa==0x82001000 ? low : pa==0x82002000 ? high:nullptr;
    }
};
int main() {
    static Apps io;
    DisplayDomain<Apps> mmu{io};
    auto &r=io.regs;
    DisplayLink d{};
    auto check=[&]() {return mmu.inspect(d,0xc4000000,0x94000000,2*panelBytes+131072);};
    assert(check()==6 && !mmu.live());
    r[0]=0x250406;r[8]=0x7c017eba;r[9]=0x6000006f;r[10]=0x5222;
    assert(check()==8 && d.walk==0x202);
    // Last usable group, not the hard-coded X1E limit of 128.
    for(unsigned i=0;i<2;i++) {
        r[512+184+i]=0x80001de0u+2*i;r[768+184+i]=0x10000;
    }
    assert(!check() && d.sids==0x11 && mmu.live());
    r[768+185]=0x20000;
    assert(!mmu.live() && check()==9);
    r[768+185]=0x03000003;
    r[0x1000/4+3]=0x1f300;
    r[0x1800/4+3]=1;
    assert(!check() && d.sids==0x21 && mmu.live());
    r[512+3]=0x80001420; r[768+3]=0x0300006a;
    assert(mmu.live());
    r[512+2]=0x80021de0;
    assert(check()==8 && d.paths[1].hits==2 && !mmu.live());
    r[512+184]=r[512+185]=0;
    r[768+2]=3;
    assert(!check() && d.sids==0x22 && mmu.live());
    unsigned offset=0x83000/4;
    r[offset+0x58/4]=2;
    assert(!mmu.live() && check()==8);
    r[offset+0x58/4]=0x200;
    r[offset]=0x27;
    assert(check()==8);
    r[offset+0x30/4]=0x809c351c;
    r[offset+0x20/4]=0x82000000;
    io.root[2]=0x82001003;io.root[3]=0x82002003;
    for(unsigned i=0;i<512;i++) {
        io.low[i]=(0x80000000ULL+(i<<21))|0x405;
        io.high[i]=(0xc0000000ULL+(i<<21))|0x405;
    }
    assert(!check() && d.sids==0x33 && d.paths[1].leaves>31 && mmu.live());
    io.low[160+21]^=1u<<21;
    assert(check()==8 && d.paths[1].error==14);
    io.low[160+21]^=1u<<21;
    assert(!check());
    r[offset+0x20/4]=0x94000000;
    assert(!mmu.live() && check()==8 && d.paths[0].error==9);
    r[offset]=0;
    r[0x1000/4+3]=0;
    assert(check()==8 && !mmu.live());
    // r17 observed a single slot matching both display SIDs. Stage 2
    // at CB107 is a fixture until measured. VMID 3 never means CB3.
    r[768+2]=0x3000002;
    r[0x1000/4+2]=0x36b03;r[0x1800/4+2]=1;
    r[0x1000/4+107]=3;r[0x1800/4+107]=1;
    unsigned a=0x82000/4,b=0xeb000/4;
    assert(!check() && d.paths[1].second==107 && d.sids==0x44 && mmu.live());
    r[b]=1;
    assert(!mmu.live() && check()==8);
    r[b+12]=0x20060;r[b+8]=0x82003000;
    io.s2[2]=0x8000047d;io.s2[3]=0xc00004fd;
    assert(!check() && d.paths[0].bytes==3*panelBytes+131072 && d.paths[0].walked==2);
    r[a]=1;r[a+12]=0x809c351c;r[a+8]=0x82000000;
    assert(!check() && d.paths[0].leaves>31 && d.paths[1].walked>d.paths[1].leaves);
    io.s2[2]^=1ull<<30;
    assert(check()==8 && !mmu.live());
    io.s2[2]^=1ull<<30;
    io.s2[3]^=64; // write-only, never sufficient to scan out
    assert(check()==8 && d.paths[0].why==M6Stage2::Permission);
    io.s2[3]^=64;
    r[b+0x58/4]=8; assert(check()==8 && d.paths[0].error==17);
    r[b+0x58/4]=0;assert(!check());
    r[0x1000/4+107]=4; assert(!mmu.live() && check()==8);
    r[0x1000/4+107]=3;r[0x1000/4+2]=0x30203;
    assert(check()==8 && d.paths[0].error==15);
    r[0x1000/4+2]=0x36b03;assert(!check());
    // Our drivers have tables of their own in macOS's memory by the time an external display comes, for the video unit, the sound and the NPU. They are in other banks,
    // and nobody looks at them for the display's sake.
    for (unsigned k:{100u,103u,104u}) {
        r[0x1000/4+k]=0x1f300;r[0x1800/4+k]=1;r[0x80000/4+k*1024]=1;
        r[0x80000/4+k*1024+12]=0x809c351c;r[0x80000/4+k*1024+8]=0x45600000;r[0x80000/4+k*1024+9]=3;
    }
    io.looks=io.refused=0;
    assert(!check() && mmu.live() && !io.refused && io.looks>4);
    // Each look refused once, as when the kernel has no room: never a table that is not there, and never "all is well".
    for (unsigned n=1,all=io.looks;n<=all;n++) {
        io.looks=0;io.refusedLook=n;
        assert(check() && !mmu.live());
    }
    io.refusedLook=0;
    assert(!check() && mmu.live());
    // The display's own tables where they may not be looked at: in macOS's memory, or reserved. The root, a table below it, and the root of the second stage.
    for (uint64_t closed:{0x345600000ULL,0x82004000ULL}) {
        // What the second stage answers for the first one's tables is that same address, so this is refused when it is looked at.
        const auto second=[&](unsigned config,unsigned low,unsigned high) {r[b+12]=config;r[b+8]=low;r[b+9]=high;};
        second(0x20060,unsigned(closed),unsigned(closed>>32));
        io.refused=0;assert(check()==8 && !mmu.live() && d.paths[0].error==22 && io.refused);
        second(0x20060,0x82003000,0);assert(!check());
        r[b]=0;                                     // the first stage alone
        r[a+8]=unsigned(closed);r[a+9]=unsigned(closed>>32);
        io.refused=0;assert(check()==8 && !mmu.live() && d.paths[0].error==11 && io.refused);
        r[a+8]=0x82000000;r[a+9]=0;
        const uint64_t was=io.root[3];
        io.root[3]=closed|3;
        io.refused=0;assert(check()==8 && !mmu.live() && d.paths[0].error==11 && io.refused);
        io.root[3]=was;r[b]=1;
        assert(!check() && mmu.live());
    }
    r[b+8]^=0x1000; assert(!mmu.live());
    puts("PASS CB2 + CB107, two-stage read-only scanout, S1 table IPA, VMID and permissions");
    puts("PASS APPS 186 groups, masked display routes, disabled CB, active identity, faults and alias rejection");
}
