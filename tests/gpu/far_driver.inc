// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Device::next and Device::turnipFar of GpuDriver.h (test_gpu.py puts them in): what comes next is on the disk before a register is touched, nothing is
// touched while the GPU has work, a switch that was not prepared touches nothing, and the last line is for what was read.
#undef NDEBUG
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include "FarMemory.h"

static bool working;
namespace turnip { static bool pending() {return working;} }
namespace m7 {
struct Device {
    unsigned touched=0, actlr=0x21;
    struct {
        std::string waiting, disk;
        char *early=nullptr;
        unsigned offset=0, limit=512*1024;
        int hardError=0;
        bool hard=true, takes=true;
        bool kept() const {return waiting.empty();}
        __attribute__((format(printf,2,3))) void line(const char *format,...) {
            char text[768];
            va_list ap;
            va_start(ap,format);
            assert(vsnprintf(text,sizeof(text),format,ap)<int(sizeof(text)));
            va_end(ap);
            waiting+=text;
        }
        void flush() {if (!takes) return;disk+=waiting;waiting.clear();}
    } journal;
    // The last whole line on the disk says what this is.
    unsigned touch(unsigned value=0) {
        ++touched;
        assert(!working && journal.waiting.empty());
        const auto &d=journal.disk;
        assert(!d.empty() && d.back()=='\n' && d.compare(d.rfind('\n',d.size()-2)+1,12,"M7 far next ")==0);
        return value;
    }
    // The platform's driver: it looks, or says each register before it writes it.
    bool cache(surface6::CacheAsk::What what,unsigned,surface6::CacheAsk &a) {
        a.size=touch(5);a.state=2;
        for (unsigned at=0x41240;what!=surface6::CacheAsk::Look && at<0x41258;at+=8) {if (!a.next(a.who,at,0)) {a.why=surface6::CacheAsk::NotSaid;return true;}touch();}
        return true;
    }
    unsigned rd(unsigned) {return touch(6);}
    void wr(unsigned,unsigned) {touch();}
    unsigned mmu(unsigned at) {assert(at==0x10004);++touched;assert(!working);return actlr;}
    void mmu(unsigned at,unsigned value) {assert(at==0x10004);touch();actlr=value;}
    FarMemory<Device> far_;
    // turnipFar
};
}
static bool ends(const std::string &text,const char *with) {return text.size()>=strlen(with) && !text.compare(text.size()-strlen(with),strlen(with),with);}

int main()
{
    // As SurfaceGPU::worker makes it (IONewZero): zeroed memory, and no constructor. What a constructor would have set is null there. 27.3-1.0.8 to
    // 1.0.10 kept a reference to the device in FarMemory, and every wish ended the kernel.
    auto &d=*static_cast<m7::Device *>(calloc(1,sizeof(m7::Device)));
    new (&d.journal) decltype(d.journal);          // of this test alone: strings
    d.actlr=0x21;                                  // the register
    // At the start the cache is turned on by itself, but not before the journal is on the disk, and not while the GPU has work.
    {
        auto &s=*static_cast<m7::Device *>(calloc(1,sizeof(m7::Device)));
        new (&s.journal) decltype(s.journal);
        for (int how=0;how<4;how++) {
            s.journal.hard=how!=0;s.journal.hardError=how==1 ? 5:0;s.journal.offset=how==2 ? s.journal.limit:0;working=how==3;
            s.turnipFar(0x10000);
            assert(!s.touched && s.journal.disk.empty() && !m7::cacheNow && !s.far_.begun);
        }
        working=false;s.turnipFar(0x10000);
        assert(s.touched && m7::cacheNow==2 && s.far_.numbered && s.journal.disk.compare(0,34,"M7 far next the GPU's share (2)\nM7")==0);
        const unsigned touched=s.touched;
        s.turnipFar(0x10000);
        assert(s.touched==touched);
        s.turnipFar(0x10000,true);                     // after a recovery the GPU gets its numbers again, and nothing else is written
        assert(s.touched==touched+2 && m7::cacheNow==2);
        m7::cacheWish=0;s.turnipFar(0x10000);
        assert(!m7::cacheNow && !s.far_.numbered);
    }
    d.turnipFar(0x10000);
    assert(!d.touched && d.journal.disk.empty());
    m7::prefetchWish=1;
    d.turnipFar(0x10000);
    assert(!d.touched && m7::prefetchNow==-1);
    assert(ends(d.journal.disk,"M7 far step=0 of 8: nothing = 0 state=0 why=0 read=0 cache=0 why=0 numbered=0 prefetch=-1 why=7 actlr=0 was=0\n"));
    m7::prefetchWish=0;d.turnipFar(0x10000);
    assert(!d.touched && !m7::prefetchNow && !m7::cacheNow);
    working=true;
    m7::farLook=1<<8|1;d.turnipFar(0x10000);
    assert(!d.touched);
    working=false;d.turnipFar(0x10000);
    assert(d.touched==1 && ends(d.journal.disk,"M7 far next the SMMU's ACTLR (1)\nM7 far step=1 of 8: the SMMU's ACTLR = 21 state=0 why=0 read=1 cache=0 why=0 numbered=0 prefetch=0 why=0 actlr=0 was=0\n"));
    m7::prefetchWish=1;d.turnipFar(0x10000);
    assert(d.actlr==0x323 && m7::prefetchNow==1 && d.journal.disk.find("M7 far next ACTLR with prefetch (323)\n")!=std::string::npos);
    m7::farLook=2<<8|7;d.turnipFar(0x10000);
    assert(ends(d.journal.disk,"M7 far next the GPU's 3c01 (7)\nM7 far step=7 of 8: the GPU's 3c01 = 6 state=0 why=0 read=41 cache=0 why=0 numbered=0 prefetch=1 why=0 actlr=323 was=21\n"));
    d.actlr=0x21;
    d.turnipFar(0x10000,true);                         // the GPU lost its power and is back
    assert(d.actlr==0x323 && m7::prefetchNow==1);
    const unsigned touched=d.touched;
    m7::farLook=3<<8|77;d.turnipFar(0x10000);
    assert(d.touched==touched && strstr(m7::farText,"step=77 of 8: nothing = 0 state=0 why=8"));
    // Each way in which the line may not be on the disk, and then the same step once more.
    char memory=0;
    for (int how=0;how<5;how++) {
        auto &j=d.journal;
        if (how==0) j.takes=false;
        if (how==1) j.offset=j.limit;
        if (how==2) j.hardError=5;
        if (how==3) j.early=&memory;
        if (how==4) j.hard=false;
        const unsigned before=d.touched;
        m7::farLook=unsigned(10+2*how)<<8|2;d.turnipFar(0x10000);
        assert(d.touched==before && strstr(m7::farText,"step=2 of 8: nothing = 0 state=0 why=9"));
        j.takes=j.hard=true;j.offset=0;j.hardError=0;j.early=nullptr;
        m7::farLook=unsigned(11+2*how)<<8|2;d.turnipFar(0x10000);
        assert(d.touched==before+1 && strstr(m7::farText,"step=2 of 8: the GPU's share = 5 state=2 why=0"));
    }
    puts("each step is on the disk before it is taken, or is not taken: ok");
}
