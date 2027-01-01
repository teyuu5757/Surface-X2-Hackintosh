// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A message to the always-on processor (Aoss.h and Guoguang's QcomQmp.c), against
// a stand-in for its half of the link.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include "../../platform/Aoss.h"
using surface6::Aoss;

alignas(8) static uint32_t ram[0x400/4], bell[0x1000/4];
uint8_t *stubMemory(uint64_t address, unsigned size, bool write)
{
    assert(write);
    if (address==0x0c300000) {assert(size==0x400);return reinterpret_cast<uint8_t *>(ram);}
    assert(address==0x03e04000 && size==0x1000);
    return reinterpret_cast<uint8_t *>(bell);
}
static uint32_t was;
static enum {Works, NoLink, NoTake} mode;
static std::string heard;
static unsigned slept, turn, others;
// What the processor does between two looks.
void stubSleep(unsigned ms)
{
    slept+=ms;
    if (others) {assert(turn==1 && ram[9]==was);if (!--others) turn=0;return;}     // somebody else is at the box, and nothing of ours is written meanwhile
    assert(turn==1);
    if (mode==NoLink) return;
    if (ram[9]==0xffff) ram[10]=0xffff;
    if (ram[11]==0xffff) {ram[12]=0xffff;ram[5]=0xffff;}
    if (ram[0x40/4+14] && mode!=NoTake) {
        assert(ram[0x40/4+14]==0x64);
        heard=reinterpret_cast<char *>(ram+0x40/4+15);
        ram[0x40/4+14]=0;
    }
}
static void fresh(bool open)
{
    memset(ram,0,sizeof(ram));memset(bell,0xaa,sizeof(bell));
    ram[0]=0x4d41494c;ram[1]=1;ram[3]=0xffff;ram[13]=0x80;ram[14]=0x40+14*4;
    if (open) ram[5]=ram[9]=ram[10]=ram[11]=ram[12]=0xffff;
    heard.clear();slept=0;
}
int main()
{
    const char *text="{class: gpu, res: acd, val: 1}";
    for (bool open:{false,true}) {
        fresh(open);mode=Works;
        Aoss a;
        assert(a.send(text,turn)==Aoss::Sent && heard==text && a.reached==4 && slept<40);
        assert(ram[4]==(open ? 0u:0xffffu));        // a link that the firmware left open is used as it is
        // Only the one register of the doorbell, with client 0 and signal 0.
        for (unsigned i=0;i<0x1000/4;i++) assert(bell[i]==(i==3 ? 0u:0xaaaaaaaau));
    }
    fresh(false);ram[0]=0;{Aoss a;assert(a.send(text,turn)==Aoss::NoDescriptor && bell[3]==0xaaaaaaaa && !ram[9]);}
    fresh(false);ram[14]=0x3f0;{Aoss a;assert(a.send(text,turn)==Aoss::NoDescriptor && !ram[9]);}
    fresh(false);mode=NoLink;{Aoss a;assert(a.send(text,turn)==Aoss::NoLink && slept==2000 && !ram[0x40/4+14]);}
    // Not taken: the box is empty again afterwards.
    fresh(false);mode=NoTake;{Aoss a;assert(a.send(text,turn)==Aoss::NotTaken && heard.empty() && !ram[0x40/4+14]);}
    fresh(true);mode=NoTake;ram[0x40/4+14]=0x64;{Aoss a;assert(a.send(text,turn)==Aoss::Refused && ram[0x40/4+14]==0x64);}
    // In its turn: it waits for the one before it, and gives up after ten seconds. The turn is given back whatever came of it.
    assert(!turn);
    fresh(true);mode=Works;was=ram[9];turn=1;others=700;{Aoss a;assert(a.send(text,turn)==Aoss::Sent && heard==text && !turn && slept>=700);}
    fresh(true);was=ram[9];turn=1;others=20000;{Aoss a;assert(a.send(text,turn)==Aoss::NoTurn && heard.empty() && turn==1 && slept<10001);}
    puts("PASS one message to the always-on processor: link opened or found open, not answered, not taken, and one driver at a time");
}
