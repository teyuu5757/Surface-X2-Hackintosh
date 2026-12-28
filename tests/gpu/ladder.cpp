// SPDX-License-Identifier: MIT
// The rows of the GPU's frequency table, opened one by one (GpuLadder.h).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "../../drivers/gpu/GpuLadder.h"
using m7::Ladder;

struct Disk {
    char word[9]{};
    bool there=false;
    void put(const Ladder &l) {l.print(word);there=true;assert(strlen(word)==8);Ladder back;assert(back.parse(word));}
    bool is(const char *w) const {return !strcmp(word,w);}
};
// Windows of 50 ms until the note has news, at most N.
static unsigned work(Ladder &l,unsigned level,unsigned n,unsigned each=3) {
    for (unsigned i=1;i<=n;i++) if (l.used(level,50,each)) return i;
    return 0;
}
int main() {
    Disk d;Ladder l;
    // The first start: the adaptive clock is on the disk as being tried before it is used.
    assert(l.begin(nullptr) && l.most()==3);d.put(l);assert(d.is("a?p3t0c9"));
    // A minute at 572 MHz, not at another row, and with real work.
    assert(!work(l,1,5000) && !work(l,4,5000) && work(l,3,5000)==1200);
    // Each row goes on the disk before it is used.
    l=l.next();d.put(l);assert(d.is("a+p3t4c9") && l.most()==4);
    assert(!work(l,3,5000) && work(l,4,5000)==1200);l=l.next();d.put(l);assert(d.is("a+p4t5c9"));
    // Little work takes longer than a minute: 300 submissions.
    {Ladder slow=l;unsigned n=0;while (!slow.used(5,50,n%20==0)) ++n;assert(n+1>1200 && slow.done==300);}
    // Switched off as usual: the mark goes, and the next start begins at what is proven, then goes on.
    {Ladder off=l;assert(off.rest() && !off.rest());off.print(d.word);assert(d.is("a+p4t0c9"));
     Ladder on;assert(on.begin(d.word) && on.most()==4 && work(on,4,5000)==200);on=on.next();on.print(d.word);assert(d.is("a+p4t5c9"));}
    // The machine froze at 820 MHz: never again above 760.
    {Ladder on;assert(on.begin(d.word));on.print(d.word);assert(d.is("a+p4t0c4") && on.most()==4 && !work(on,4,5000));
     Ladder again;assert(again.begin(d.word) && again.most()==4 && again.ceiling==4);}
    // The driver saw the hang itself, at the row being tried and at a proven one.
    {Ladder hung=l;hung.lock(5);hung.print(d.word);assert(d.is("a+p4t0c4"));
     hung.lock(4);hung.print(d.word);assert(d.is("a+p3t0c3") && hung.most()==3);
     // At 572 MHz and below it was not the row.
     hung.lock(3);hung.print(d.word);assert(d.is("a+p3t0c3"));
     Ladder idle=l;idle.lock(1);idle.print(d.word);assert(d.is("a+p4t0c9"));}
    // All of them, and then nothing more to say.
    for (unsigned row=5;row<=9;row++) {assert(l.trying==row && work(l,row,5000));l=l.next();}
    d.put(l);assert(d.is("a+p9t0c9") && l.most()==9 && !work(l,9,9000));
    {Ladder on;assert(on.begin(d.word) && on.most()==9 && !on.rest());}
    // A new version takes over what the last one has proven, of its six rows, and what it has locked.
    {Ladder on;assert(on.inherit("a+p5t0c6",6) && on.most()==5);on.print(d.word);assert(d.is("a?p5t0c9"));
     assert(work(on,5,5000)==1200);on=on.next();on.print(d.word);assert(d.is("a+p5t6c9"));
     assert(on.inherit("a+p4t5c6",6));on.print(d.word);assert(d.is("a?p4t0c4"));       // it ended at 820 MHz
     assert(on.inherit("a+p4t0c4",6));on.print(d.word);assert(d.is("a?p4t0c4"));
     // As the Surface has it after 27.3-0.0.4: 1350 MHz at once, a minute later proven; frozen there, 1185 MHz.
     assert(on.inherit("a+p7t0c9",9) && on.most()==9);on.print(d.word);assert(d.is("a+p8t9c9"));
     {Ladder ran=on;assert(work(ran,9,5000)==1200);ran=ran.next();Disk e;e.put(ran);assert(e.is("a+p9t0c9"));}
     {Ladder off=on;assert(off.rest() && off.most()==8);Disk e;e.put(off);Ladder again;assert(again.begin(e.word) && work(again,8,5000)==200 && again.next().most()==9);}
     {Ladder froze;assert(froze.begin(d.word) && froze.most()==8 && froze.ceiling==8);}
     {Ladder shorter=on;shorter.limit(6);assert(shorter.most()==6 && !shorter.trying);Disk e;e.put(shorter);}
     assert(on.inherit("a+p7t0c7",9) && on.most()==7 && on.ceiling==7);
     assert(on.inherit("a+p9t0c9",9) && on.most()==9 && !on.trying);
     Ladder no;assert(no.begin(nullptr) && !no.inherit("a-p3t0c3",6) && !no.inherit("a?p3t0c6",6) && !no.inherit("",6));no.print(d.word);assert(d.is("a?p3t0c9"));}
    // The first try of the adaptive clock ended the machine, or it hung at 572 MHz: without it, as until 27.3-0.0.2.
    {Ladder on;assert(!on.begin("a?p3t0c9") && on.most()==3 && on.ceiling==3);on.print(d.word);assert(d.is("a-p3t0c3"));
     assert(!on.begin(d.word) && !work(on,3,5000));
     Ladder hung;hung.begin(nullptr);hung.lock(3);assert(hung.adaptive=='-' && hung.most()==3);}
    // Switched off within the first minute: undecided, and tried again.
    {Ladder on;on.begin(nullptr);assert(on.rest());on.print(d.word);assert(d.is("a.p3t0c9"));assert(on.begin(d.word) && on.adaptive=='?');}
    // A shorter table.
    {Ladder few;few.begin("a+p5t0c9");few.limit(4);assert(few.most()==4 && !work(few,4,5000));few.limit(1);assert(few.most()==3);}
    // Anything else in the file: nothing above 572 MHz, no adaptive clock.
    for (const char *bad:{"","ok      ","a+p9t0c8","a+p4t6c9","a+p4t4c9","a+p5t0c4","a?p3t4c9","a+p2t0c9","a+p4t5c4","A+p4t0c9"}) {
        Ladder on;assert(!on.begin(bad) && on.most()==3);
    }
    puts("PASS rows of the GPU's clock opened one by one, each on the disk first, a frozen one locked at the next start");
}
