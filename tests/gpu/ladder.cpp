// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The rows of the GPU's frequency table, tried from the highest down and proven by the GPU's work (GpuLadder.h).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "../../drivers/gpu/GpuLadder.h"
using m7::Ladder;

struct Disk {
    char word[9]{};
    void put(const Ladder &l) {l.print(word);assert(strlen(word)==8);Ladder back;assert(back.parse(word));}
    bool is(const char *w) const {return !strcmp(word,w);}
};
// Windows of 50 ms in which the GPU works BUSY of them, until the note has news, at most N.
static unsigned work(Ladder &l,unsigned level,unsigned n,unsigned busy,unsigned each=3) {
    for (unsigned i=1;i<=n;i++) if (l.used(level,50,busy,each)) return i;
    return 0;
}
int main() {
    Disk d;Ladder l;
    // The first start: the adaptive clock is on the disk as being tried before it is used, at 572 MHz.
    assert(l.begin(nullptr) && l.most()==3);d.put(l);assert(d.is("a?p3t0c9"));
    // Twenty seconds of work there, not at another row; a desktop's will do, which never keeps the GPU busy without a pause.
    assert(!work(l,1,5000,50) && !work(l,4,5000,50) && work(l,3,5000,25)==800);
    // Then the highest row, on the disk before it is used.
    l=l.next();d.put(l);assert(d.is("a+p3t9c9") && l.most()==9);
    // As on the Surface with 27.3-0.0.22: a desktop alone does not prove it, however long it goes on.
    {Ladder desk=l;assert(!work(desk,9,20000,17) && desk.busyMs>=Ladder::prove && !desk.fullMs);
     // 0.8 seconds without a pause do. One window with a pause does not count.
     assert(!work(desk,9,15,50) && !work(desk,9,100,47) && work(desk,9,5,48)==1);
     desk=desk.next();d.put(desk);assert(d.is("a+p9t0c9") && desk.most()==9 && !work(desk,9,9000,50));
     Ladder on;assert(on.begin(d.word) && on.most()==9 && !on.rest() && !on.open());}
    // Work without a pause alone is not enough either, nor at another row, nor in a few submissions.
    {Ladder load=l;assert(!work(load,9,399,50) && work(load,9,1,50)==1);
     load=l;assert(!work(load,8,9000,50) && !load.busyMs);
     load=l;assert(work(load,9,9000,50,0)==0 && load.used(9,50,50,300));}
    // More work than time is time.
    {Ladder load=l;assert(!load.used(9,50,70,3) && load.busyMs==50);}
    // The machine reset at the highest row: one row down each time, until one holds.
    d.put(l);
    for (unsigned row=8;row>=4;row--) {
        Ladder on;assert(on.begin(d.word) && on.most()==row && on.ceiling==row && on.trying==row && on.proven==3);
        d.put(on);const char want[9]={'a','+','p','3','t',char('0'+row),'c',char('0'+row),0};assert(d.is(want));
        if (row==7) {
            Ladder held=on;assert(work(held,7,5000,50)==400);held=held.next();Disk e;e.put(held);
            assert(e.is("a+p7t0c7"));Ladder after;assert(after.begin(e.word) && after.most()==7 && !after.trying);
        }
    }
    {Ladder on;assert(on.begin(d.word) && on.most()==3 && on.ceiling==3 && !on.trying);on.print(d.word);assert(d.is("a+p3t0c3"));}
    // Switched off as usual: the mark goes, and the next start tries the same row again.
    {Ladder off=l;assert(off.rest() && !off.rest() && off.most()==3);off.print(d.word);assert(d.is("a+p3t0c9"));
     Ladder on;assert(on.begin(d.word) && on.most()==9 && on.trying==9);
     // And so does a desktop that comes back in the same start.
     assert(off.open() && !off.open() && off.most()==9);}
    // The driver saw the hang itself, at the row being tried and at a proven one.
    {Ladder hung=l;hung.lock(9);hung.print(d.word);assert(d.is("a+p3t0c8") && hung.most()==3);
     Ladder on;assert(on.begin(d.word) && on.most()==8);
     Ladder held;held.parse("a+p8t0c8");held.lock(8);held.print(d.word);assert(d.is("a+p7t0c7"));
     // At 572 MHz and below it was not the row.
     hung=l;hung.lock(3);hung.print(d.word);assert(d.is("a+p3t0c9"));}
    // A new version. The rows of the versions up to 27.3-0.0.22 were proven by time alone: only the adaptive clock is taken over.
    {Ladder on;assert(on.inherit("a+p9t0c9",false) && on.most()==9);on.print(d.word);assert(d.is("a+p3t9c9"));
     assert(on.inherit("a+p8t0c8",false));on.print(d.word);assert(d.is("a+p3t9c9"));
     // Those of a version that proves them as this one does stay as they are, and so does what it has locked.
     assert(on.inherit("a+p9t0c9",true) && on.most()==9 && !on.trying);
     assert(on.inherit("a+p3t9c9",true));on.print(d.word);assert(d.is("a+p3t8c8"));
     assert(on.inherit("a+p7t0c7",true) && on.most()==7 && on.ceiling==7 && !on.trying);
     assert(on.inherit("a+p3t0c9",true) && on.trying==9);
     Ladder no;assert(no.begin(nullptr) && !no.inherit("a-p3t0c3",false) && !no.inherit("a?p3t0c6",false) && !no.inherit("",false));
     no.print(d.word);assert(d.is("a?p3t0c9"));}
    // The first try of the adaptive clock ended the machine, or it hung at 572 MHz: without it, as until 27.3-0.0.2.
    {Ladder on;assert(!on.begin("a?p3t0c9") && on.most()==3 && on.ceiling==3);on.print(d.word);assert(d.is("a-p3t0c3"));
     assert(!on.begin(d.word) && !work(on,3,5000,50) && !on.open());
     Ladder hung;hung.begin(nullptr);hung.lock(3);assert(hung.adaptive=='-' && hung.most()==3);}
    // Switched off before that is decided: tried again.
    {Ladder on;on.begin(nullptr);assert(on.rest());on.print(d.word);assert(d.is("a.p3t0c9"));assert(on.begin(d.word) && on.adaptive=='?');}
    // A shorter table: nothing that the note does not name.
    {Ladder few;few.begin("a+p5t0c5");few.limit(4);assert(few.most()==4 && !few.trying);few.limit(1);assert(few.most()==3);
     few=l;few.limit(6);assert(few.most()==3 && !few.trying && few.ceiling==6);}
    // Anything else in the file: nothing above 572 MHz, no adaptive clock.
    for (const char *bad:{"","ok      ","a+p9t0c8","a+p4t4c9","a+p5t0c4","a+p5t4c9","a?p3t4c9","a+p2t0c9","a+p4t5c4","A+p4t0c9"}) {
        Ladder on;assert(!on.begin(bad) && on.most()==3);
    }
    puts("PASS rows of the GPU's clock from the highest down, each on the disk first, proven by work without a pause, one row down after a reset");
}
