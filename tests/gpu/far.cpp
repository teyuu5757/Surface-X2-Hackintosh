// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The GPU's share of the system cache and its SMMU's prefetch (FarMemory.h), on a model of the cache's controller that knows what belongs to whom, and
// that ends the test when something is touched that the journal does not have yet.
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <map>
#include <string>
#include "../../drivers/gpu/FarMemory.h"

struct Model {
    using Far=m7::FarMemory<Model>;
    std::map<unsigned,unsigned> cache, gpu, smmu;
    unsigned writes=0, reads=0, delays=0, told=0;
    bool there=true, deaf=false, lockedTable=false, lockedSmmu=false, stuck=false;
    bool announced=false;       // the journal has what comes now
    bool mayRead=false;         // one of the last steps: only these read the GPU's registers
    unsigned full=~0u;          // so many lines the journal still takes
    std::string last;
    Model() {
        cache[0x64000]=0x06000000;cache[0x6400c]=12u<<28;
        cache[0x41000+64+8]=0xfff;cache[0x41000+64+0x14]=7680*1024/12>>6;cache[1*0x1000+4]=1;        // the processors'
        for (unsigned n:{6u,12u,22u}) {cache[0x41000+64*n+0x14]=77;cache[0x42040]|=1u<<n;}              // the audio processor's
        for (unsigned n:{9u,11u}) cache[n*0x1000+4]=2;
        gpu[0x3c00]=7;gpu[0x3c01]=0;gpu[0x3c02]=0;smmu[0x10004]=0x21;
    }
    bool back=false;            // on the way back, which goes without the journal
    bool next(const char *what,unsigned) {
        if (told>=full) return announced=back;
        last=what;++told;
        return announced=true;
    }
    bool farOpen() {return there;}
    unsigned far(unsigned place,unsigned offset) {
        assert(announced && place<Far::Places && offset<Far::windowBytes && !(offset&3));
        // A share's state in the second and the third window, never in a bank; the tables' size in the first, as the audio driver does it.
        if (offset<0x40000) assert((offset&0xfff)==4 && place!=Far::First);
        else assert(place!=Far::Every);
        ++reads;
        return cache[offset];
    }
    void far(unsigned place,unsigned offset,unsigned value) {
        assert(announced && place==Far::All && offset<Far::windowBytes && !(offset&3));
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
    unsigned rd(unsigned reg) {assert(announced && mayRead && reg>=0x3c00 && reg<=0x3c02);++reads;return gpu[reg];}
    void wr(unsigned reg,unsigned value) {assert(announced && (reg==0x3c01 || reg==0x3c02));++writes;gpu[reg]=value;}
    // The switch reads ACTLR once more before it says what it will write: a step has read it in this start.
    unsigned mmu(unsigned at) {assert(at==0x10004);++reads;return smmu[at];}
    void mmu(unsigned at,unsigned value) {assert(announced && at==0x10004);++writes;if (!lockedSmmu) smmu[at]=value;}
    void delay(unsigned) {++delays;}
};
using Far=m7::FarMemory<Model>;

static unsigned asked=0;
static unsigned step(unsigned n) {return ++asked<<8|n;}
static bool ask(Model &m,Far &f,unsigned cache,unsigned prefetch,unsigned look) {m.announced=false;return f.serve(m,cache,prefetch,look);}
// Every step that a switch asks for, one after the other.
static unsigned readAll(Model &m,Far &f) {
    unsigned look=f.lookedFor;
    for (unsigned n=1;n<=10;n++) assert(ask(m,f,f.triedCache,f.triedPrefetch,look=step(n)));
    return look;
}

int main() {
    static_assert(Far::first(9)==0x02492500 && Far::second(9)==0x09249249 && Far::Ahead==0x303 && Far::count==15);
    for (unsigned n=0;n<Far::count;n++) static_assert(Far::prefetchNeeds==1 && Far::cacheNeeds==0x3fe);
    for (auto [text,number] : std::initializer_list<std::pair<const char *,unsigned>>{{"1",1},{"13",13},{"99",99},{"0",0},{"",0},{"100",0},{"1x",0},{"-1",0},{" 1",0}})
        assert(m7::farNumber(text)==number);
    {   // Nobody asked: nothing is touched.
        Model m;Far f;f.bank=0x10000;
        assert(!ask(m,f,0,0,0) && !m.writes && !m.reads && !m.told && !f.opened);
    }
    for (unsigned n=1;n<=Far::count;n++) {   // A step reads one register, after the journal has it, and writes nothing.
        Model m;Far f;f.bank=0x10000;
        m.mayRead=n>10 && n<14;
        const unsigned look=step(n);
        assert(ask(m,f,0,0,look) && m.reads==1 && !m.writes && m.told==1 && m.last==Far::steps[n-1].name && f.seen==1u<<(n-1) && !f.stepWhy);
        assert(!ask(m,f,0,0,look) && m.reads==1);
        assert(f.value[n-1]==(n==1 ? 0x21u:n==2 || n==6 ? 0x06000000u:n==3 ? 12u<<28:n==11 ? 7u:n>6 && n<11 ? 2u:n==14 ? 10240u:n==15 ? 1u:0u));
        // The same one again is asked for with the same number.
        assert(ask(m,f,0,0,step(n)) && m.reads==2);
    }
    for (unsigned n:{0u,16u,255u}) {
        Model m;Far f;
        assert(ask(m,f,0,0,step(n)) && !m.reads && !m.told && f.stepWhy==Far::NoStep && !f.seen);
    }
    {   // No window: the step says so, and the SMMU's works all the same.
        Model m;m.there=false;Far f;f.bank=0x10000;
        assert(ask(m,f,0,0,step(2)) && f.stepWhy==Far::NoWindow && !m.reads && !f.seen);
        assert(ask(m,f,0,0,step(1)) && !f.stepWhy && f.seen==1);
    }
    {   // The switches refuse until each place on their way was read, and touch nothing until then.
        Model m;Far f;f.bank=0x10000;
        assert(ask(m,f,0,1,0) && f.prefetch()==-1 && f.mmuWhy==Far::NotRead && !m.reads && !m.writes);
        assert(ask(m,f,2,1,0) && f.cache()==-1 && f.why==Far::NotRead && !m.reads && !m.writes);
        for (unsigned left=2;left<=10;left++) {
            Model o;Far g;g.bank=0x10000;
            unsigned look=0;
            for (unsigned n=1;n<=10;n++) if (n!=left) assert(ask(o,g,0,0,look=step(n)));
            const unsigned reads=o.reads;
            assert(ask(o,g,1,0,look) && g.why==Far::NotRead && o.reads==reads && !o.writes);
            assert(ask(o,g,1,1,look) && g.prefetch()==1);          // which needs the first one only
        }
    }
    {   // On, the walker's too, back to the GPU's alone, off. The other shares stay as they are. Nobody reads the GPU's registers.
        Model m;Far f;f.bank=0x10000;
        const auto others=m.cache;
        const unsigned look=readAll(m,f);
        assert(ask(m,f,1,0,look) && f.cache()==1 && f.numbered && m.gpu[0x3c01]==0x02492500 && m.gpu[0x3c02]==0x09249249 && m.last=="the GPU uses its number");
        assert(m.cache[0x41000+64*9+0x14]==10240 && m.cache[0x41000+64*9+8]==0xfff && m.cache[0x41000+64*9+0x10]==1u<<12 && m.cache[0x9004]==1);
        for (unsigned rule:{0x80u,0x88u,0x08u,0x40u}) assert(m.cache[0x42000+rule]>>9&1);
        for (unsigned rule:{0x10u,0x18u,0x20u,0x28u,0x30u,0x38u}) assert(!(m.cache[0x42000+rule]>>9&1));
        assert(ask(m,f,2,0,look) && f.cache()==2 && m.cache[0xb004]==1 && m.cache[0x41000+64*11+0x10]==(1u<<8|1u<<12) && m.gpu[0x3c01]==0x02492500);
        assert(!(m.cache[0x42080]>>11&1) && m.cache[0x42040]>>11&1);
        assert(ask(m,f,1,0,look) && f.cache()==1 && m.cache[0xb004]==2 && m.cache[0x9004]==1 && m.gpu[0x3c02]==0x09249249);
        assert(ask(m,f,0,0,look) && f.cache()==0 && !f.numbered && m.cache[0x9004]==2 && !m.gpu[0x3c01] && !m.gpu[0x3c02]);
        for (unsigned n:{1u,6u,12u,22u}) for (unsigned at:{0u,8u,0x10u,0x14u}) {
            const auto was=others.find(0x41000+64*n+at);
            assert(m.cache[0x41000+64*n+at]==(was==others.end() ? 0:was->second));
        }
        // Set up once, and then only turned on: 3 writes for that, 2 for the GPU's numbers.
        const unsigned before=m.writes;
        assert(ask(m,f,1,0,look) && f.cache()==1 && m.writes-before==5);
    }
    {   // The prefetch keeps the other bits, and goes back to what was there.
        Model m;Far f;f.bank=0x10000;
        const unsigned look=step(1);
        assert(ask(m,f,0,0,look) && ask(m,f,0,1,look) && f.prefetch()==1 && m.smmu[0x10004]==0x323 && f.actlr==0x323 && f.actlrBefore==0x21);
        assert(ask(m,f,0,0,look) && f.prefetch()==0 && m.smmu[0x10004]==0x21);
        m.lockedSmmu=true;
        assert(ask(m,f,0,1,look) && f.prefetch()==-1 && f.mmuWhy==Far::NotTaken && m.smmu[0x10004]==0x21 && !ask(m,f,0,1,look));
        assert(ask(m,f,0,0,look) && f.prefetch()==0);
    }
    for (int how=0;how<4;how++) {   // What does not go as it should is left alone, and not tried again before the wish changes.
        Model m;Far f;f.bank=0x10000;
        if (how==0) m.cache[0x64000]=0x05000000;
        const unsigned look=readAll(m,f);
        m.lockedTable=how==1;m.deaf=how==2;m.stuck=how==3;
        assert(ask(m,f,1,0,look) && f.cache()==-1 && !f.numbered && !m.gpu[0x3c01] && !m.gpu[0x3c02]);
        assert(f.why==(how==0 ? Far::OtherCache:how==1 ? Far::NotSetUp:Far::NotOn));
        if (!how) assert(!m.writes);
        const unsigned writes=m.writes;
        assert(!ask(m,f,1,0,look) && m.writes==writes);
        assert(ask(m,f,0,0,look) && f.cache()==0 && m.writes==writes);
    }
    {   // What the journal does not take is not done: no step, and a switch stops where it is. The way back stays open.
        Model m;Far f;f.bank=0x10000;
        m.full=0;
        assert(ask(m,f,0,0,step(1)) && f.stepWhy==Far::NotSaid && !f.seen && !m.reads && !m.writes);
        for (unsigned lines=0;lines<3;lines++) {
            Model o;Far g;g.bank=0x10000;
            const unsigned look=readAll(o,g);
            o.full=o.told+lines;
            assert(ask(o,g,1,0,look) && g.cache()==-1 && g.why==Far::NotSaid && !g.numbered && !o.gpu[0x3c01] && !o.gpu[0x3c02]);
            assert(g.level==(lines==2) && !o.writes==!lines);
            o.back=true;
            assert(ask(o,g,0,0,look) && g.cache()==0 && o.cache[0x9004]==2);
        }
        Model o;Far g;g.bank=0x10000;
        const unsigned look=readAll(o,g);
        o.full=o.told;
        assert(ask(o,g,0,1,look) && g.prefetch()==-1 && g.mmuWhy==Far::NotSaid && !o.writes && o.smmu[0x10004]==0x21);
        o.full=~0u;
        assert(ask(o,g,0,0,look) && ask(o,g,1,1,look) && g.cache()==1 && g.prefetch()==1);
        o.full=o.told;o.back=true;
        assert(ask(o,g,0,0,look) && !g.cache() && !g.prefetch() && o.smmu[0x10004]==0x21 && !o.gpu[0x3c01] && o.cache[0x9004]==2);
    }
    {   // The GPU lost its power: its registers are as after a reset, and both come back.
        Model m;Far f;f.bank=0x10000;
        const unsigned look=readAll(m,f);
        assert(ask(m,f,1,1,look) && f.cache()==1 && f.prefetch()==1);
        m.gpu[0x3c01]=m.gpu[0x3c02]=0;m.smmu[0x10004]=0x21;
        f.revived();
        assert(ask(m,f,1,1,look) && f.cache()==1 && f.prefetch()==1 && m.gpu[0x3c01]==0x02492500 && m.smmu[0x10004]==0x323);
        // Or the SMMU kept its own: off is still what was there before all of it.
        m.gpu[0x3c01]=m.gpu[0x3c02]=0;
        f.revived();
        assert(ask(m,f,1,1,look) && f.prefetch()==1 && m.smmu[0x10004]==0x323);
        assert(ask(m,f,0,0,look) && f.prefetch()==0 && !f.cache() && m.smmu[0x10004]==0x21);
    }
    puts("the system cache and the prefetch, step by step: ok");
}
