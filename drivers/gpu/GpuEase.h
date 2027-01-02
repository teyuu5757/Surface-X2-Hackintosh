// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A lower clock of the GPU for pictures that need little of it, as long as they come steadily: a film, a moving wallpaper. Without this the rule (GpuScale.h) has the highest row as soon as the
// GPU is busy for 15 % of the time. The lit lock screen has 100 pictures a second of 2.9 ms each at 1350 MHz. At 760 MHz they take 4.2 ms, none is lost, and the machine takes 1.3 W less; at 572
// MHz they take 6.9 ms, and a fifth of them is lost (measured, 27.3-1.1.5).
//
// What counts is the step of the panel at which a picture should be seen (PanelClock::left): the first one after the moment at which it would be ready at the highest clock. So it HAS the time from when the
// GPU could have begun on it until then, also where that is more than a refresh: on the lock screen 30 pictures a second take 6.4 ms, begin 3.5 ms after a step, and are ready after the next one at every
// clock from 1350 to 760 MHz (27.3-1.1.7; its rule gave them a refresh at the most, asked for 1130 MHz, and never went lower). Pictures that wait for the one before them are counted together with it.
// NEED is the part of that time that the work takes at the highest clock, in 1024ths.
//
// How much longer a picture takes at a lower clock is measured and not taken from the clock, for a part of the work waits for the memory: SPEED is what a row gives of the highest one, learned from the mean
// of a hundred pictures at each. Only the next row down is guessed, as if all of it went with the clock.
//
// debug.surface_gpu_ease, 0 after every start: off, and the rule is as it was. 30 to 160: how many percent of what it has the neediest picture of the last seconds may take.
//
//   Down    only while no program has given the GPU a job for QUIET, after pictures have come steadily for WAIT, and then one row each STEP, as far as the neediest picture of the last 6 to 8 seconds
//           takes no more than that percentage there.
//   Stay    while it takes more than that and still is in time. The clock does not follow each slower picture.
//   Up      to the highest row at once: a program's job; a picture that ends less than RESERVE percent of a refresh before its step, or after it; and one that is still being made then.
//   Again   after WAIT, and for LONGEST no longer down to the row where that picture was. Who was sent up again within SOON of having come down waits twice as long the next time, up to LONGEST. So it does not go to and fro.
//
// Times are microseconds, clocks kHz.
#pragma once
#include <stdint.h>

namespace m7 {
// Each picture as the display's thread sees it end; the service's thread takes what has come since it asked last.
struct Pictures {
    static constexpr unsigned bins=8, reserve=6, whole=1024, kept=2, breath=200;
    static constexpr unsigned upTo[bins-1]={25,40,55,70,85,100,120};        // percent of a refresh
    // At the rule's row, at a lower one, and at the rule's row while programs have the GPU work, too.
    enum Kind : unsigned {Ruled,Eased,Shared,Kinds};
    uint32_t need=0, longest=0;         // since they were taken: the largest need, and the longest work in microseconds of the highest clock
    uint32_t count=0, from=0, last=0;   // FROM: how long the GPU had worked in all when the last one ended; LAST: when that was
    uint32_t alarm=0;                   // for the service's thread, which takes it
    uint32_t in[Kinds][bins]={};        // how much of a refresh the GPU worked for them
    uint32_t ends[Kinds][bins]={};      // how long before the panel's next step they ended, in eighths of a refresh
    uint32_t tight[2]={};               // at the rule's row, less than three eighths before it: those that took less than 40 percent, so they came late, and those that took more
    uint32_t cost=0;                    // the lower clock has cost them a step
    // From the service's thread: what the clock gives of the rule's, in 1024ths; a refresh; the kind; the longest work of the last seconds.
    uint32_t speed=whole, beat=0, kind=0, usual=0;
    static uint32_t read(const uint32_t &v) {return __atomic_load_n(&v,__ATOMIC_ACQUIRE);}
    static void store(uint32_t &v,uint32_t to) {__atomic_store_n(&v,to,__ATOMIC_RELEASE);}
    static void more(uint32_t &v,uint32_t mine) {for (uint32_t most=read(v);mine>most && !__atomic_compare_exchange_n(&v,&most,mine,true,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED);) {}}
    void told(uint32_t gives,uint32_t refresh,Kind what,uint32_t work) {store(speed,gives);store(beat,refresh);store(kind,what);store(usual,work);}
    bool call() {return !__atomic_exchange_n(&alarm,1u,__ATOMIC_ACQ_REL);}
    // BUSY: how long the GPU has worked in all. LEFT: to the panel's next step, 0 if nobody knows. True: it was not in time, and the service's thread is to be woken; once until that has been there.
    bool ended(uint32_t busy,uint32_t now,uint32_t left) {
        const uint32_t us=busy-from,beat=read(this->beat),told=read(speed),speed=began ? began:told<spoken ? spoken:told,kind=began ? uint32_t(Eased):read(this->kind),before=last;
        const bool first=!last || now-last>300000;      // after a pause it has more than this picture's work in it, or nobody knows
        const bool turned=told!=spoken && !began;       // the clock changed under it: how much work it was nobody knows
        began=0;spoken=told;
        store(from,busy);
        store(last,now ? now:1);
        if (first || !beat || !speed || us>0x3fffff) {lag=0;for (Was &w:was) w={};return false;}
        unsigned n=0;
        while (n<bins-1 && uint64_t(us)*100>=uint64_t(upTo[n])*beat) ++n;
        __atomic_add_fetch(&in[kind][n],1u,__ATOMIC_RELAXED);
        if (left>beat) left=0;
        if (left) {
            n=left*bins/beat;
            __atomic_add_fetch(&ends[kind][n<bins ? n:bins-1],1u,__ATOMIC_RELAXED);
            if (kind==Ruled && left*8<beat*3) __atomic_add_fetch(&tight[us*5>=beat*2],1u,__ATOMIC_RELAXED);
        }
        // As it would have been at the rule's clock: less work, and begun sooner if the one before it was in the way. If the GPU had nothing to do before it, it came no sooner.
        const uint32_t work=us*speed/whole,start=now-us,held=int32_t(start-before)<int32_t(breath) ? lag:0,could=start-held;
        lag=held+us-work;
        if (lag>2*beat) lag=2*beat;
        // Its step, from now on; less than 0: it is over.
        int32_t to=left ? int32_t(left):int32_t(could+beat-now);
        if (left) while (to-int32_t(beat)>-int32_t(lag)) to-=int32_t(beat);
        if (to<0) __atomic_add_fetch(&cost,uint32_t(kind==Eased),__ATOMIC_RELAXED);
        uint32_t mine=part(work,now+uint32_t(to)-could),sum=work;
        for (const Was &w:was) {
            const uint32_t has=now+uint32_t(to)-w.could;
            if (!w.work || has>3*beat) break;
            sum+=w.work;
            const uint32_t both=part(sum,has);
            if (mine<both) mine=both;
        }
        for (unsigned i=kept-1;i;--i) was[i]=was[i-1];
        was[0]={could,work};
        if (!turned) {more(need,mine);more(longest,work);}
        __atomic_add_fetch(&count,1u,__ATOMIC_RELEASE);
        return kind==Eased && to<int32_t(beat*reserve/100) && call();
    }
    // The one that is being made will not be in time, if it is no longer than the longest of late.
    bool overdue(uint32_t busy,uint32_t now,uint32_t left) {
        const uint32_t beat=read(this->beat),us=busy-read(from),longest=read(usual);
        if (read(kind)!=Eased || !read(last) || !beat || !us || us>0x3fffff) return false;
        const uint32_t start=now-us,could=start-(int32_t(start-last)<int32_t(breath) ? lag:0);
        int32_t to;
        if (left && left<=beat) {
            to=int32_t(left);
            const int32_t ready=int32_t(could+longest-now);
            while (to<=ready) to+=int32_t(beat);
            while (to-int32_t(beat)>ready) to-=int32_t(beat);
        } else to=int32_t(could+(longest<beat ? beat:longest)-now);
        if (to>=int32_t(beat*reserve/100) || !call()) return false;
        began=read(speed);
        return true;
    }
private:
    struct Was {uint32_t could, work;} was[kept]={};    // the last ones: when the GPU could have begun on them at the rule's clock, and how long they would have taken there
    uint32_t lag=0;                     // so much later than at the rule's clock the GPU was done with the last one
    uint32_t spoken=0;                  // the speed as it was told when the last one ended: one that the clock went down under had most of its work before
    uint32_t began=0;                   // the speed of the one that is being made, when it is ended at the highest clock
    static uint32_t part(uint32_t work,uint32_t has) {
        const uint64_t n=uint64_t(work)*whole/(int32_t(has)>0 ? has:1);
        return n<16*whole ? uint32_t(n):16*whole;
    }
};
struct Ease {
    static constexpr unsigned least=30, highest=160, quiet=1500000, calm=2000000, step=300000, span=2000000, spans=4, soon=20000000, longest=64000000, pause=300000, room=10, rows=9, enough=100;
    static constexpr unsigned whole=Pictures::whole;
    enum Why : unsigned {Off,Program,Still,Waits,Down};
    struct Seen {
        unsigned wish,beat,alone;       // the switch; from one refresh to the next; since when no program has given the GPU a job
        unsigned count,last;            // pictures in all, and when the last one ended
        unsigned busy;                  // how long the GPU had worked in all by then
        unsigned need,work;             // the largest since the last look
        bool alarm;
    };
    bool on=false, steady=false;
    unsigned why=Off, row=0, since=0, moved=0, wait=calm, turned=0, seen=0;
    unsigned peak[spans]={}, work[spans]={};
    unsigned downs=0, alarms=0, steps=0;
    uint64_t spent=0;                   // microseconds below the rule's row
    unsigned known[rows+1]={};          // what each row gives of the highest, learned from this film; 0: not yet

    void end(unsigned reason) {on=steady=false;why=reason;for (unsigned i=0;i<spans;i++) peak[i]=work[i]=0;for (unsigned &k:known) k=0;lowest=1;}
    // After a window of WALL. TOP: what the rule wants and temperature and power allow. Returns the row to be at.
    unsigned look(const Seen &s,unsigned top,const unsigned *khz,unsigned now,unsigned wall) {
        if (on && row<top) spent+=wall;
        if (!s.wish || !s.beat || top<2) {end(Off);wait=calm;return top;}      // switched off and on again it begins anew
        if (s.alone<quiet) {end(Program);return top;}
        if (!s.last || now-s.last>pause) {end(Still);return top;}
        if (!steady) {steady=true;since=turned=now;begin(s);peak[0]=s.need;work[0]=s.work;why=Waits;return top;}
        // The temperature or somebody else has the highest row lower, or lets it go: all that is known was counted from the other one.
        if (on && top!=was) {end(Waits);steady=true;since=turned=now;begin(s);return top;}
        if (now-turned>=span) {for (unsigned i=spans-1;i;--i) {peak[i]=peak[i-1];work[i]=work[i-1];}peak[0]=work[0]=0;turned=now;}
        if (peak[0]<s.need) peak[0]=s.need;
        if (work[0]<s.work) work[0]=s.work;
        if (s.alarm) {
            if (on) {
                ++alarms;
                lowest=row<top ? row+1:top;barred=now;
                wait=now-down<soon ? (wait<longest/2 ? wait*2:longest):calm;
            }
            on=false;since=now;why=Waits;begin(s);
            return top;
        }
        if (!on) {
            // Twenty pictures a second at the least: who sends one now and then is not steady.
            if (now-since<wait) return top;
            if (uint64_t(s.count-seen)*1000000<uint64_t(now-since)*20) {since=now;begin(s);return top;}
            on=true;row=top;moved=now-step;why=Down;++downs;
            down=now;was=top;
            for (unsigned &k:known) k=0;
            known[top]=whole;mean=(s.busy-from)/(s.count-seen);
        }
        if (now-down>=soon) wait=calm;
        if (lowest>1 && now-barred>=longest) lowest=1;
        learn(s,khz,top);
        // One below has to have some room as well, for what it gives is only guessed.
        if (row>lowest && known[row] && now-moved>=step && fits(row-1,khz,s.wish,room)) {--row;moved=now;++steps;begin(s);}
        return row;
    }
    // What ROW gives of the highest: as learned, or from the next higher one that is known, as if all work went with the clock.
    unsigned gives(unsigned n,const unsigned *khz) const {
        unsigned m=n;
        while (m<rows && !known[m]) ++m;
        return known[m] ? unsigned(uint64_t(known[m])*khz[n]/khz[m]):unsigned(uint64_t(whole)*khz[n]/khz[rows]);
    }
    // The neediest picture of the last seconds, and the longest, in 1024ths and microseconds of the highest clock.
    unsigned needs() const {unsigned most=0;for (const unsigned p:peak) if (most<p) most=p;return most;}
    unsigned works() const {unsigned most=0;for (const unsigned p:work) if (most<p) most=p;return most;}
private:
    unsigned lowest=1, barred=0;        // the row above the one where a picture was not in time, and when that was
    unsigned down=0, was=0;             // since when it is on, and under which highest row
    unsigned from=0, mean=0;            // how long the GPU had worked when it came to this row, and SEEN how many pictures there had been; microseconds for one at the highest row
    void begin(const Seen &s) {from=s.busy;seen=s.count;}
    bool fits(unsigned n,const unsigned *khz,unsigned wish,unsigned spare) const {return uint64_t(needs())*(100+spare)<=uint64_t(gives(n,khz))*wish;}
    // Not more than 45 percent of the work can wait for the memory. More than that is another scene, and not the row.
    void learn(const Seen &s,const unsigned *khz,unsigned top) {
        if (known[row] || s.count-seen<enough || !mean) return;
        const unsigned here=(s.busy-from)/(s.count-seen),linear=unsigned(uint64_t(whole)*khz[row]/khz[top]),most=linear+(whole-linear)*45/100,got=here ? unsigned(uint64_t(mean)*whole/here):most;
        known[row]=got<linear ? linear:got>most ? most:got;
    }
};
// What it would do if programs did not stop it: nobody follows this, it is only written down. Whoever reads the journal finds out whether a film in a window and a page that moves are as light and steady
// as a wallpaper. It can only count with the clock that there is, as if all work went with it.
struct Would {
    Ease ease{};
    uint64_t at[Ease::rows]={};         // microseconds at each row while programs have the GPU work, and pictures come
    unsigned shared=0;                  // as often an alarm in that time
    void look(Ease::Seen s,unsigned top,const unsigned *khz,unsigned now,unsigned wall) {
        const bool programs=s.alone<Ease::quiet;
        if (!s.wish) s.wish=100;
        s.alone=~0u;
        const unsigned row=ease.row;
        s.alarm=ease.on && row<top && uint64_t(s.need)*100>uint64_t(ease.gives(row,khz))*(100-Pictures::reserve);
        if (programs && s.alarm) ++shared;
        if (ease.on && row && row<=Ease::rows && !ease.known[row]) ease.known[row]=ease.gives(row,khz);
        const unsigned to=ease.look(s,top,khz,now,wall);
        if (programs && ease.why>=Ease::Waits && to && to<=Ease::rows) at[to-1]+=wall;
    }
};
// What "sysctl debug.surface_gpu_pictures" shows (SurfaceGPU.cpp): a copy from the service's last look, for the driver's own may go.
struct PictureNote {
    static inline uint32_t why,row,beat,need,speed,alarms,cost,votes,tight[2],in[Pictures::Kinds][Pictures::bins],ends[Pictures::Kinds][Pictures::bins];
    static void say(const Ease &e,const Pictures &p,uint32_t sets) {
        const auto copy=[](uint32_t &to,uint32_t v) {Pictures::store(to,v);};
        copy(why,e.why);copy(row,e.on ? e.row:0);copy(beat,Pictures::read(p.beat));copy(need,e.needs()*100/Pictures::whole);copy(speed,Pictures::read(p.speed)*100/Pictures::whole);copy(tight[0],Pictures::read(p.tight[0]));copy(tight[1],Pictures::read(p.tight[1]));copy(alarms,e.alarms);copy(cost,Pictures::read(p.cost));copy(votes,sets);
        for (unsigned k=0;k<Pictures::Kinds;k++) for (unsigned i=0;i<Pictures::bins;i++) {copy(in[k][i],Pictures::read(p.in[k][i]));copy(ends[k][i],Pictures::read(p.ends[k][i]));}
    }
};
} // namespace m7
