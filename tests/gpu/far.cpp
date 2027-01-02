// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The GPU's share of the system cache and its SMMU's prefetch (FarMemory.h), together with the platform's own code for the cache (SystemCache.h), on a
// model of the cache's controller that knows what belongs to whom, and that ends the test when something is written that the journal does not have yet.
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <map>
#include <string>
#include "../../drivers/gpu/FarMemory.h"

struct Model {
    using Far=m7::FarMemory<Model>;
    std::map<unsigned,unsigned> tables, gpu, smmu;
    unsigned writes=0, reads=0, delays=0, told=0;
    surface6::SystemCache<Model> platform{};
    bool there=true, locked=false, deaf=false, lockedTable=false, lockedSmmu=false, stuck=false;
    bool announced=false;       // the journal has what comes now
    bool mayRead=false;         // one of the last steps: only these read the GPU's registers
    unsigned full=~0u;          // so many lines the journal still takes
    std::string last;
    Model() {
        tables[0x64000]=0x06000000;tables[0x6400c]=12u<<28;
        tables[0x41000+64+8]=0xfff;tables[0x41000+64+0x14]=7680*1024/12>>6;tables[1*0x1000+4]=1;        // the processors'
        for (unsigned n:{6u,12u,22u}) {tables[0x41000+64*n+0x14]=77;tables[0x42040]|=1u<<n;}              // the audio processor's
        for (unsigned n:{9u,11u}) tables[n*0x1000+4]=2;
        gpu[0x3c00]=7;gpu[0x3c01]=0;gpu[0x3c02]=0;smmu[0x10004]=0x21;
    }
    bool back=false;            // on the way back, which goes without the journal
    bool redone=false;          // after a recovery, what has been done in this start
    unsigned place=0;           // the last register of the cache that the journal was told of
    bool next(const char *what,unsigned number) {
        const bool table=!strcmp(what,"the cache's");
        assert(table==locked);
        if (told>=full && !back) return announced=false;
        if (table) place=number; else last=what;
        ++told;
        return announced=true;
    }
    // The platform's driver, as PlatformClient reaches it.
    bool cache_(surface6::CacheAsk &a) {if (there) platform.ask(*this,a);return there;}
    bool cache(surface6::CacheAsk::What what,unsigned number,surface6::CacheAsk &a) {
        assert(announced && !a.size && !a.state && !a.why && (what==surface6::CacheAsk::Look || ((number==9 || number==11) && a.next)));
        a.what=what;a.number=number;
        return cache_(a);
    }
    using Llcc=surface6::SystemCache<Model>;
    void lock() {assert(!locked);locked=true;}
    void unlock() {assert(locked);locked=false;}
    bool open() {return locked;}
    void pause() {assert(locked);++delays;}
    uint32_t get(unsigned window,uint32_t offset) {
        assert(locked && window<Llcc::Windows && offset<Llcc::bytes && !(offset&3));
        // A share's state in the second and the third window, never in a bank; the tables' size in the first, as the audio driver does it.
        if (offset<0x40000) assert((offset&0xfff)==4 && window!=Llcc::First);
        else assert(window!=Llcc::Every);
        ++reads;
        return tables[offset];
    }
    void set(unsigned window,uint32_t offset,uint32_t value) {
        assert(locked && window==Llcc::All && offset<Llcc::bytes && !(offset&3));
        // Each has a line of its own in the journal, but for the two writes that end a change which is on its way.
        assert(place==offset || (offset<0x40000 && ((offset&0xfff)==8 || ((offset&0xfff)==0 && !(value&1)))));
        ++writes;
        const unsigned mine=1u<<9|1u<<11;
        if (offset<0x40000) {
            const unsigned n=offset/0x1000,reg=offset&0xfff;
            assert(n==9 || n==11);
            if (reg==8) {assert(value==1);tables[offset-4]&=~16u;return;}
            assert(reg==0);
            // The share is set up before it is turned on, and the GPU uses no number while that happens.
            assert(gpu[0x3c01]==0 && gpu[0x3c02]==0);
            if (value==(1u<<1|1)) assert(tables[0x41000+64*n+0x14] && tables[0x42040]>>n&1);
            if (!(value&1) && !deaf) tables[n*0x1000+4]=(stuck ? 3u:value>>1&1 ? 1u:2u)|16u;
            return;
        }
        if (offset>=0x42000 && offset<0x43000) {assert(!((tables[offset]^value)&~mine));tables[offset]=value;return;}
        assert(offset>=0x41000+64*9 && offset<0x41000+64*12 && !(offset>=0x41000+64*10 && offset<0x41000+64*11));
        if (!lockedTable) tables[offset]=value;
    }
    unsigned rd(unsigned reg) {assert(announced && mayRead && reg>=0x3c00 && reg<=0x3c02);++reads;return gpu[reg];}
    void wr(unsigned reg,unsigned value) {assert((announced || redone) && (reg==0x3c01 || reg==0x3c02));++writes;gpu[reg]=value;}
    // The switch reads ACTLR once more before it says what it will write: a step has read it in this start.
    unsigned mmu(unsigned at) {assert(at==0x10004);++reads;return smmu[at];}
    void mmu(unsigned at,unsigned value) {assert((announced || redone) && at==0x10004);++writes;if (!lockedSmmu) smmu[at]=value;}
};
using Far=m7::FarMemory<Model>;

static unsigned asked=0;
static unsigned step(unsigned n) {return ++asked<<8|n;}
static bool ask(Model &m,Far &f,unsigned cache,unsigned prefetch,unsigned look) {m.announced=false;return f.serve(m,cache,prefetch,look);}
// Every step that a switch asks for, one after the other.
static unsigned readAll(Model &m,Far &f) {
    unsigned look=f.lookedFor;
    for (unsigned n=1;n<=5;n++) assert(ask(m,f,f.triedCache,f.triedPrefetch,look=step(n)));
    return look;
}

int main() {
    static_assert(Far::first(9)==0x02492500 && Far::second(9)==0x09249249 && Far::Ahead==0x303 && Far::count==8);
    static_assert(Far::prefetchNeeds==1 && Far::cacheNeeds==6);
    for (auto [text,number] : std::initializer_list<std::pair<const char *,unsigned>>{{"1",1},{"13",13},{"99",99},{"0",0},{"",0},{"100",0},{"1x",0},{"-1",0},{" 1",0}})
        assert(m7::farNumber(text)==number);
    assert(m7::cacheWish==2 && !m7::prefetchWish);          // on by itself, and off
    {   // Nobody asked: nothing is touched.
        Model m;Far f;f.bank=0x10000;
        assert(!ask(m,f,0,0,0) && !m.writes && !m.reads && !m.told);
    }
    for (unsigned n=1;n<=Far::count;n++) {   // A step reads one register or one share, after the journal has it, and writes nothing.
        Model m;Far f;f.bank=0x10000;
        m.mayRead=n>5;
        const unsigned look=step(n);
        assert(ask(m,f,0,0,look) && m.reads && !m.writes && m.told==1 && m.last==Far::steps[n-1].name && f.seen==1u<<(n-1) && !f.stepWhy);
        const unsigned reads=m.reads;
        assert(!ask(m,f,0,0,look) && m.reads==reads);
        assert(f.value[n-1]==(n==1 ? 0x21u:n==4 ? 10240u:n==5 ? 77u:n==6 ? 7u:0u) && f.state[n-1]==(n==2 || n==3 ? 2u:n==4 ? 1u:0u));
        // The same one again is asked for with the same number.
        assert(ask(m,f,0,0,step(n)) && m.reads>reads);
    }
    for (unsigned n:{0u,9u,255u}) {
        Model m;Far f;
        assert(ask(m,f,0,0,step(n)) && !m.reads && !m.told && f.stepWhy==Far::NoStep && !f.seen);
    }
    {   // No window: the step says so, and the SMMU's works all the same.
        Model m;m.there=false;Far f;f.bank=0x10000;
        assert(ask(m,f,0,0,step(2)) && f.stepWhy==Far::NoWindow && !m.reads && !f.seen);
        assert(ask(m,f,0,0,step(1)) && !f.stepWhy && f.seen==1);
    }
    {   // The prefetch refuses until its place was read, and touches nothing until then.
        Model m;Far f;f.bank=0x10000;
        assert(ask(m,f,0,1,0) && f.prefetch()==-1 && f.mmuWhy==Far::NotRead && !m.reads && !m.writes);
        // That for the cache looks by itself, each share once, and says so first.
        assert(ask(m,f,2,0,0) && f.cache()==2 && !f.why && f.seen==Far::cacheNeeds && f.numbered && m.tables[0x9004]==1 && m.tables[0xb004]==1);
        for (unsigned lines=0;lines<2;lines++) {                  // the looks need the journal like everything else
            Model o;o.full=lines;Far g;g.bank=0x10000;
            assert(ask(o,g,2,0,0) && g.cache()==-1 && g.why==Far::NotSaid && !o.writes && g.seen==(lines ? 2u:0u));
        }
        Model o;o.there=false;Far g;g.bank=0x10000;
        assert(ask(o,g,2,0,0) && g.cache()==-1 && g.why==Far::NoWindow && !o.reads && !o.writes && !o.gpu[0x3c01]);
    }
    {   // On, the walker's too, back to the GPU's alone, off. The other shares stay as they are. Nobody reads the GPU's registers.
        Model m;Far f;f.bank=0x10000;
        const auto others=m.tables;
        const unsigned look=readAll(m,f);
        assert(ask(m,f,1,0,look) && f.cache()==1 && f.numbered && m.gpu[0x3c01]==0x02492500 && m.gpu[0x3c02]==0x09249249 && m.last=="the GPU uses its number");
        assert(m.tables[0x41000+64*9+0x14]==10240 && m.tables[0x41000+64*9+8]==0xfff && m.tables[0x41000+64*9+0x10]==1u<<12 && m.tables[0x9004]==1);
        for (unsigned rule:{0x80u,0x88u,0x08u,0x40u}) assert(m.tables[0x42000+rule]>>9&1);
        for (unsigned rule:{0x10u,0x18u,0x20u,0x28u,0x30u,0x38u}) assert(!(m.tables[0x42000+rule]>>9&1));
        assert(ask(m,f,2,0,look) && f.cache()==2 && m.tables[0xb004]==1 && m.tables[0x41000+64*11+0x10]==(1u<<8|1u<<12) && m.gpu[0x3c01]==0x02492500);
        assert(!(m.tables[0x42080]>>11&1) && m.tables[0x42040]>>11&1);
        assert(ask(m,f,1,0,look) && f.cache()==1 && m.tables[0xb004]==2 && m.tables[0x9004]==1 && m.gpu[0x3c02]==0x09249249);
        assert(ask(m,f,0,0,look) && f.cache()==0 && !f.numbered && m.tables[0x9004]==2 && !m.gpu[0x3c01] && !m.gpu[0x3c02]);
        for (unsigned n:{1u,6u,12u,22u}) for (unsigned at:{0u,8u,0x10u,0x14u}) {
            const auto was=others.find(0x41000+64*n+at);
            assert(m.tables[0x41000+64*n+at]==(was==others.end() ? 0:was->second));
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
        const unsigned look=readAll(m,f);
        if (how==0) {m.tables[0x64000]=0x05000000;m.platform={};}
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
        // A word, the 14 registers of a share, a word, the one that turns it on, and a word for the GPU's number.
        for (unsigned lines=0;lines<=18;lines++) {
            Model o;Far g;g.bank=0x10000;
            const unsigned look=readAll(o,g);
            o.full=o.told+lines;
            assert(ask(o,g,1,0,look) && g.cache()==(lines==18 ? 1:-1) && g.why==(lines==18 ? Far::Fine:Far::NotSaid));
            assert(g.numbered==(lines==18) && !o.gpu[0x3c01]==(lines<18) && g.level==(lines>=17) && !o.writes==(lines<2));
            assert(!o.tables[0x41000+64*9+0x14]==(lines<15) && o.tables[0x9004]==(lines>=17 ? 1u:2u));
            o.back=true;
            assert(ask(o,g,0,0,look) && g.cache()==0 && o.tables[0x9004]==2);
            // What was broken off is done from its beginning once the journal takes lines again.
            o.back=false;o.full=~0u;
            assert(ask(o,g,1,0,look) && g.cache()==1 && g.numbered && o.tables[0x41000+64*9+0x14]==10240 && o.tables[0x9004]==1);
            for (unsigned rule:{0x80u,0x88u,0x08u,0x40u}) assert(o.tables[0x42000+rule]>>9&1);
            assert(o.tables[0x41000+64*9+8]==0xfff && o.tables[0x41000+64*9+0x10]==1u<<12);
        }
        Model o;Far g;g.bank=0x10000;
        const unsigned look=readAll(o,g);
        o.full=o.told;
        assert(ask(o,g,0,1,look) && g.prefetch()==-1 && g.mmuWhy==Far::NotSaid && !o.writes && o.smmu[0x10004]==0x21);
        o.full=~0u;
        assert(ask(o,g,0,0,look) && ask(o,g,1,1,look) && g.cache()==1 && g.prefetch()==1);
        o.full=o.told;o.back=true;
        assert(ask(o,g,0,0,look) && !g.cache() && !g.prefetch() && o.smmu[0x10004]==0x21 && !o.gpu[0x3c01] && o.tables[0x9004]==2);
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
        // When the journal takes nothing any more, what has been done in this start is done again all the same. Until 27.3-1.1.18 the GPU was without its share from then on.
        assert(ask(m,f,2,1,look) && f.cache()==2 && f.prefetch()==1);
        m.gpu[0x3c01]=m.gpu[0x3c02]=0;m.smmu[0x10004]=0x21;
        m.full=m.told;m.redone=true;
        f.revived();
        assert(ask(m,f,2,1,look) && f.cache()==2 && !f.why && f.numbered && f.prefetch()==1 && m.gpu[0x3c01]==0x02492500 && m.smmu[0x10004]==0x323);
    }
    puts("the system cache and the prefetch, step by step: ok");
}
