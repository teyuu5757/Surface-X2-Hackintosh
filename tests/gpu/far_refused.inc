// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Device::turnipFar of GpuDriver.h (test_gpu.py puts it in) while FarMemory.h does not allow it: no wish touches a register, each is answered, and the
// journal has a line for each new one.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include "FarMemory.h"

static_assert(!m7::farAllowed, "allowed again: this test has to say under which conditions");
static bool working;
namespace turnip { static bool pending() {return working;} }
namespace m7 {
struct Device {
    [[noreturn]] static unsigned touched() {puts("a register was touched");exit(1);}
    bool farOpen() {touched();}
    unsigned far(unsigned,unsigned) {touched();}
    void far(unsigned,unsigned,unsigned) {touched();}
    unsigned rd(unsigned) {touched();}
    void wr(unsigned,unsigned) {touched();}
    unsigned mmu(unsigned) {touched();}
    void mmu(unsigned,unsigned) {touched();}
    void delay(unsigned) {}
    struct {
        unsigned lines=0;
        char last[500]="";
        template<class... A> void line(const char *format,A... a) {lines++;snprintf(last,sizeof(last),format,a...);}
    } journal;
    FarMemory<Device> far_{*this};
    // turnipFar
};
}

int main()
{
    m7::Device d;
    d.turnipFar(0x10000);
    assert(!d.journal.lines && !m7::cacheNow && !m7::prefetchNow);
    for (bool busy : {false,true}) {
        working=busy;
        const unsigned lines=d.journal.lines;
        m7::farLook++;d.turnipFar(0x10000);
        assert(d.journal.lines==lines+1 && !m7::cacheNow && !m7::prefetchNow && !strncmp(d.journal.last,"M7 far refused",14));
        m7::prefetchWish=1;d.turnipFar(0x10000);
        assert(d.journal.lines==lines+2 && m7::prefetchNow==-1 && !m7::cacheNow);
        m7::cacheWish=2;d.turnipFar(0x10000);d.turnipFar(0x10000);
        assert(d.journal.lines==lines+3 && m7::cacheNow==-1 && m7::prefetchNow==-1 && !strcmp(m7::farText,m7::farRefusal));
        d.turnipFar(0x10000,true);                 // the GPU lost its power and is back
        assert(d.journal.lines==lines+3);
        m7::cacheWish=m7::prefetchWish=0;d.turnipFar(0x10000);
        assert(d.journal.lines==lines+4 && !m7::cacheNow && !m7::prefetchNow);
    }
    puts("wishes for the system cache and the prefetch are refused: ok");
}
