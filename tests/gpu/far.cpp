// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The GPU's share of the system cache and its SMMU's prefetch (FarMemory.h), on a model of the cache's controller that knows what belongs to whom.
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <map>
#include "../../drivers/gpu/FarMemory.h"

struct Model {
    using Far=m7::FarMemory<Model>;
    std::map<unsigned,unsigned> cache, gpu, smmu;
    unsigned writes=0, delays=0;
    bool there=true, deaf=false, lockedTable=false, lockedGpu=false, lockedSmmu=false, stuck=false;
    Model() {
        cache[0x64000]=0x06000000;cache[0x6400c]=12u<<28;
        cache[0x41000+64+8]=0xfff;cache[0x41000+64+0x14]=7680*1024/12>>6;cache[1*0x1000+4]=1;        // the processors'
        for (unsigned n:{6u,12u,22u}) {cache[0x41000+64*n+0x14]=77;cache[0x42040]|=1u<<n;}              // the audio processor's
        for (unsigned n:{9u,11u}) cache[n*0x1000+4]=2;
        gpu[0x3c01]=0;gpu[0x3c02]=0;smmu[0x10004]=0x21;
    }
    bool farOpen() {return there;}
    unsigned far(unsigned place,unsigned offset) {
        assert(place==Far::First || place==Far::Every);
        assert(offset<Far::windowBytes && !(offset&3));
        return cache[offset];
    }
    void far(unsigned place,unsigned offset,unsigned value) {
        assert(place==Far::All && offset<Far::windowBytes && !(offset&3));
        ++writes;
        const unsigned mine=1u<<9|1u<<11;
        if (offset<0x40000) {
            const unsigned n=offset/0x1000,reg=offset&0xfff;
            assert(n==9 || n==11);
            if (reg==8) {assert(value==1);cache[offset-4]&=~16u;return;}
            assert(reg==0);
            // The share is set up before it is turned on, and the GPU uses no number while that happens.
            assert(gpu[0x3c01]==0 && gpu[0x3c02]==0);
            if (value==(1u<<1|1)) assert(cache[0x41000+64*n+0x14] && cache[0x42040]>>n&1);
            if (!(value&1) && !deaf) cache[n*0x1000+4]=(stuck ? 3u:value>>1&1 ? 1u:2u)|16u;
            return;
        }
        if (offset>=0x42000 && offset<0x43000) {assert(!((cache[offset]^value)&~mine));cache[offset]=value;return;}
        assert(offset>=0x41000+64*9 && offset<0x41000+64*12 && !(offset>=0x41000+64*10 && offset<0x41000+64*11));
        if (!lockedTable) cache[offset]=value;
    }
    unsigned rd(unsigned reg) {assert(reg==0x3c01 || reg==0x3c02);return gpu[reg];}
    void wr(unsigned reg,unsigned value) {assert(reg==0x3c01 || reg==0x3c02);++writes;if (!lockedGpu) gpu[reg]=value;}
    unsigned mmu(unsigned at) {assert(at==0x10004);return smmu[at];}
    void mmu(unsigned at,unsigned value) {assert(at==0x10004);++writes;if (!lockedSmmu) smmu[at]=value;}
    void delay(unsigned) {++delays;}
};

int main() {
    using Far=m7::FarMemory<Model>;
    static_assert(Far::first(9)==0x02492500 && Far::second(9)==0x09249249 && Far::Ahead==0x303);
    {   // Nobody asked: nothing is touched. A look writes nothing.
        Model m;Far f(m);f.bank=0x10000;
        assert(!f.serve(0,0,0) && !m.writes && !f.opened);
        assert(f.serve(0,0,1) && f.looked && !m.writes && f.banks==12 && f.actlr==0x21 && f.state[1]==2 && !f.cache() && !f.prefetch());
        assert(!f.serve(0,0,1));
    }
    {   // On, the walker's too, back to the GPU's alone, off. The other shares stay as they are.
        Model m;Far f(m);f.bank=0x10000;
        const auto others=m.cache;
        assert(f.serve(1,0,0) && f.cache()==1 && m.gpu[0x3c01]==0x02492500 && m.gpu[0x3c02]==0x09249249);
        assert(m.cache[0x41000+64*9+0x14]==10240 && m.cache[0x41000+64*9+8]==0xfff && m.cache[0x41000+64*9+0x10]==1u<<12 && m.cache[0x9004]==1);
        for (unsigned rule:{0x80u,0x88u,0x08u,0x40u}) assert(m.cache[0x42000+rule]>>9&1);
        for (unsigned rule:{0x10u,0x18u,0x20u,0x28u,0x30u,0x38u}) assert(!(m.cache[0x42000+rule]>>9&1));
        assert(f.serve(2,0,0) && f.cache()==2 && m.cache[0xb004]==1 && m.cache[0x41000+64*11+0x10]==(1u<<8|1u<<12) && m.gpu[0x3c01]==0x02492500);
        assert(!(m.cache[0x42080]>>11&1) && m.cache[0x42040]>>11&1);
        assert(f.serve(1,0,0) && f.cache()==1 && m.cache[0xb004]==2 && m.cache[0x9004]==1 && m.gpu[0x3c02]==0x09249249);
        assert(f.serve(0,0,0) && f.cache()==0 && m.cache[0x9004]==2 && !m.gpu[0x3c01] && !m.gpu[0x3c02]);
        for (unsigned n:{1u,6u,12u,22u}) for (unsigned at:{0u,8u,0x10u,0x14u}) {
            const auto was=others.find(0x41000+64*n+at);
            assert(m.cache[0x41000+64*n+at]==(was==others.end() ? 0:was->second));
        }
        // Set up once, and then only turned on.
        const unsigned before=m.writes;
        assert(f.serve(1,0,0) && f.cache()==1 && m.writes-before==7);
    }
    {   // The prefetch keeps the other bits, and goes back to what was there.
        Model m;Far f(m);f.bank=0x10000;
        assert(f.serve(0,1,0) && f.prefetch()==1 && m.smmu[0x10004]==0x323 && !f.cache());
        assert(f.serve(0,0,0) && f.prefetch()==0 && m.smmu[0x10004]==0x21);
        m.lockedSmmu=true;
        assert(f.serve(0,1,0) && f.prefetch()==-1 && m.smmu[0x10004]==0x21 && !f.serve(0,1,0));
    }
    {   // Another cache, no window, tables that do not take, a share that does not come on: refused, and the GPU keeps no number.
        for (int how=0;how<6;how++) {
            Model m;Far f(m);f.bank=0x10000;
            if (how==0) m.cache[0x64000]=0x05000000;
            if (how==1) m.there=false;
            if (how==2) m.lockedTable=true;
            if (how==3) m.deaf=true;
            if (how==4) m.stuck=true;
            if (how==5) m.lockedGpu=true;
            assert(f.serve(1,0,0) && f.cache()==-1 && !m.gpu[0x3c01] && !m.gpu[0x3c02]);
            if (how<2) assert(!m.writes);
            const unsigned writes=m.writes;
            assert(!f.serve(1,0,0) && m.writes==writes);
            assert(f.why==(how==0 ? Far::OtherCache:how==1 ? Far::NoWindow:how==2 ? Far::NotSetUp:how<5 ? Far::NotOn:Far::NotTaken));
        }
    }
    {   // The GPU lost its power: its registers are as after a reset, and both come back.
        Model m;Far f(m);f.bank=0x10000;
        assert(f.serve(1,1,0) && f.cache()==1 && f.prefetch()==1);
        m.gpu[0x3c01]=m.gpu[0x3c02]=0;m.smmu[0x10004]=0x21;
        f.revived();
        assert(f.serve(1,1,0) && f.cache()==1 && f.prefetch()==1 && m.gpu[0x3c01]==0x02492500 && m.smmu[0x10004]==0x323);
    }
    puts("the system cache and the prefetch: ok");
}
