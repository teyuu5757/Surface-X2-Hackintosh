// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A lower clock of the GPU for pictures that need little of it, as long as they come steadily: a film, a moving wallpaper. Without this the rule (GpuScale.h) has the highest row as soon as the
// GPU is busy for 15 % of the time. The lit lock screen has 100 pictures a second of 2.9 ms each at 1350 MHz. At 760 MHz they take 4.2 ms, none is lost, and the machine takes 1.3 W less; at 572
// MHz they take 6.9 ms, and a fifth of them is lost (measured, 27.3-1.1.5).
//
// What counts is the step of the panel at which a picture should be seen (PanelClock::left). WindowServer does not always begin at once, so a picture has HAS microseconds: from when the GPU begins
// on it to that step, or a whole refresh, whichever is less. Its step is the one that it would reach at the highest clock. NEED is the clock at which it would take all of that.
//
// debug.surface_gpu_ease, 0 after every start: off, and the rule is as it was. 30 to 160: how many percent of what it has the neediest picture of the last seconds may take. It is counted as if the work
// went with the clock. In truth part of it waits for the memory, and 1350 to 760 MHz costs 1.5 times the time and not 1.8: so more than 100 may be right, which is for the machine to show.
//
//   Down    only while no program has given the GPU a job for QUIET, after pictures have come steadily for WAIT, and then one row each STEP, as far as the neediest picture of the last 6 to 8 seconds
//           takes no more than that percentage there.
//   Stay    while it takes more than that and still is in time. The clock does not follow each slower picture.
//   Up      to the highest row at once: a program's job; a picture that ends less than RESERVE percent of a refresh before its step, or after it; and one that is still being made then.
//   Again   after WAIT. Who was sent up again within SOON of having come down waits twice as long the next time, up to LONGEST. So it does not go to and fro.
//
// Times are microseconds, clocks kHz.
#pragma once
#include <stdint.h>

namespace m7 {
// Each picture as the display's thread sees it end; the service's thread takes what has come since it asked last.
struct Pictures {
    static constexpr unsigned bins=8, reserve=6;
    static constexpr unsigned upTo[bins-1]={25,40,55,70,85,100,120};        // percent of a refresh
    // At the rule's row, at a lower one, and at the rule's row while programs have the GPU work, too.
    enum Kind : unsigned {Ruled,Eased,Shared,Kinds};
    uint32_t need=0;                    // the largest since it was taken
    uint32_t count=0, from=0, last=0;   // FROM: how long the GPU had worked in all when the last one ended; LAST: when that was
    uint32_t alarm=0;                   // for the service's thread, which takes it
    uint32_t in[Kinds][bins]={};        // how much of a refresh the GPU worked for them
    uint32_t ends[Kinds][bins]={};      // how long before the panel's next step they ended, in eighths of a refresh
    uint32_t cost=0;                    // the lower clock may have cost them a step
    uint32_t began=0;                   // the lower clock of the one that is being made, when it is ended at the highest
    // From the service's thread: the clock, the rule's, a refresh, and the kind.
    uint32_t khz=0, top=0, beat=0, kind=0;
    static uint32_t read(const uint32_t &v) {return __atomic_load_n(&v,__ATOMIC_ACQUIRE);}
    static void store(uint32_t &v,uint32_t to) {__atomic_store_n(&v,to,__ATOMIC_RELEASE);}
    void told(uint32_t clock,uint32_t ruled,uint32_t refresh,Kind what) {store(khz,clock);store(top,ruled);store(beat,refresh);store(kind,what);}
    bool call() {return !__atomic_exchange_n(&alarm,1u,__ATOMIC_ACQ_REL);}
    // BUSY: how long the GPU has worked in all. LEFT: to the panel's next step, 0 if nobody knows. True: it was not in time, and the service's thread is to be woken; once until that has been there.
    bool ended(uint32_t busy,uint32_t now,uint32_t left) {
        const uint32_t us=busy-from,top=read(this->top),beat=read(this->beat),khz=began ? began:read(this->khz),kind=began ? uint32_t(Eased):read(this->kind);
        const bool first=!last || now-last>300000;      // after a pause it has more than this picture's work in it, or nobody knows
        began=0;
        store(from,busy);
        store(last,now ? now:1);
        if (first || !beat || !khz) return false;
        unsigned n=0;
        while (n<bins-1 && uint64_t(us)*100>=uint64_t(upTo[n])*beat) ++n;
        __atomic_add_fetch(&in[kind][n],1u,__ATOMIC_RELAXED);
        uint32_t has=beat;
        if (left && left<=beat) {
            n=left*bins/beat;
            __atomic_add_fetch(&ends[kind][n<bins ? n:bins-1],1u,__ATOMIC_RELAXED);
            // SAVED: how much sooner it would have ended at the rule's clock, at the most. A step that fell into that time was its own.
            const uint32_t saved=khz<top ? us-uint32_t(uint64_t(us)*khz/top):0,past=beat-left;
            const bool missed=past<saved;
            if (missed) __atomic_add_fetch(&cost,1u,__ATOMIC_RELAXED);
            const uint32_t had=missed ? us-past:us+left;
            if (had<has) has=had;
        }
        if (us) {
            const uint64_t wants=uint64_t(us)*khz/(has ? has:1);
            const uint32_t mine=wants<~0u ? uint32_t(wants):~0u;
            for (uint32_t most=read(need);mine>most && !__atomic_compare_exchange_n(&need,&most,mine,true,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED);) {}
        }
        __atomic_add_fetch(&count,1u,__ATOMIC_RELEASE);
        return kind==Eased && us+beat*reserve/100>has && call();
    }
    // The one that is being made will not be in time. Its step is the first that is at least half a refresh after its beginning.
    bool overdue(uint32_t busy,uint32_t left) {
        const uint32_t beat=read(this->beat),us=busy-read(from);
        if (read(kind)!=Eased || !read(last) || !beat || !us || int32_t(us)<0) return false;
        uint32_t to=us<beat ? beat-us:0;
        if (left && left<=beat && us+left>=beat/2 && left<to) to=left;
        if (to>=beat*reserve/100 || !call()) return false;
        began=read(khz);
        return true;
    }
};
struct Ease {
    static constexpr unsigned least=30, highest=160, quiet=1500000, calm=2000000, step=300000, span=2000000, spans=4, soon=20000000, longest=64000000, pause=300000, room=10, rows=9;
    enum Why : unsigned {Off,Program,Still,Waits,Down};
    struct Seen {
        unsigned wish,beat,alone;       // the switch; from one refresh to the next; since when no program has given the GPU a job
        unsigned count,last;            // pictures in all, and when the last one ended
        unsigned need;                  // the largest since the last look
        bool alarm;
    };
    bool on=false, steady=false;
    unsigned why=Off, row=0, since=0, moved=0, wait=calm, turned=0, seen=0;
    unsigned peak[spans]={};
    unsigned downs=0, alarms=0, steps=0;
    uint64_t spent=0;                   // microseconds below the rule's row

    void end(unsigned reason) {on=steady=false;why=reason;for (unsigned &p:peak) p=0;}
    // After a window of WALL. TOP: what the rule wants and temperature and power allow. Returns the row to be at.
    unsigned look(const Seen &s,unsigned top,const unsigned *khz,unsigned now,unsigned wall) {
        if (on && row<top) spent+=wall;
        if (!s.wish || !s.beat || top<2) {end(Off);wait=calm;return top;}      // switched off and on again it begins anew
        if (s.alone<quiet) {end(Program);return top;}
        if (!s.last || now-s.last>pause) {end(Still);return top;}
        if (!steady) {steady=true;since=turned=now;seen=s.count;peak[0]=s.need;why=Waits;return top;}
        if (now-turned>=span) {for (unsigned i=spans-1;i;--i) peak[i]=peak[i-1];peak[0]=0;turned=now;}
        if (peak[0]<s.need) peak[0]=s.need;
        if (s.alarm) {
            if (on) {
                ++alarms;
                wait=now-down<soon ? (wait<longest/2 ? wait*2:longest):calm;
            }
            on=false;since=now;why=Waits;
            return top;
        }
        if (!on) {
            // Twenty pictures a second at the least: who sends one now and then is not steady.
            if (now-since<wait) return top;
            if (uint64_t(s.count-seen)*1000000<uint64_t(now-since)*20) {since=now;seen=s.count;return top;}
            on=true;row=top;moved=now-step;why=Down;++downs;
            down=now;was=top;
        }
        if (now-down>=soon) wait=calm;
        // The temperature or somebody else had it lower, and lets it go: not to stay where the neediest picture does not fit.
        if (row>=was && top>was) for (row=1;row<top && !fits(row,khz,s.wish,0);) ++row;
        was=top;
        if (row>top) row=top;
        // One below has to have some room as well, for the work is not quite the same at every clock.
        if (row>1 && now-moved>=step && fits(row-1,khz,s.wish,room)) {--row;moved=now;++steps;}
        return row;
    }
    // The neediest picture of the last seconds, in kHz.
    unsigned needs() const {unsigned most=0;for (const unsigned p:peak) if (most<p) most=p;return most;}
private:
    unsigned down=0, was=0;             // since when it is on; the highest row at the last look
    bool fits(unsigned n,const unsigned *khz,unsigned wish,unsigned spare) const {return uint64_t(needs())*(100+spare)<=uint64_t(khz[n])*wish;}
};
// What it would do if programs did not stop it: nobody follows this, it is only written down. Whoever reads the journal finds out whether a film in a window and a page that moves are as light and steady
// as a wallpaper. It can only count with the clock that there is, as if the work went with it.
struct Would {
    Ease ease{};
    uint64_t at[Ease::rows]={};         // microseconds at each row while programs have the GPU work, and pictures come
    unsigned shared=0;                  // as often an alarm in that time
    void look(Ease::Seen s,unsigned top,const unsigned *khz,unsigned now,unsigned wall) {
        const bool programs=s.alone<Ease::quiet;
        if (!s.wish) s.wish=90;
        s.alone=~0u;
        s.alarm=ease.on && ease.row<top && uint64_t(s.need)*100>uint64_t(khz[ease.row])*(100-Pictures::reserve);
        if (programs && s.alarm) ++shared;
        const unsigned row=ease.look(s,top,khz,now,wall);
        if (programs && ease.why>=Ease::Waits && row && row<=Ease::rows) at[row-1]+=wall;
    }
};
// What "sysctl debug.surface_gpu_pictures" shows (SurfaceGPU.cpp): a copy from the service's last look, for the driver's own may go.
struct PictureNote {
    static inline uint32_t why,row,beat,need,alarms,cost,votes,in[Pictures::Kinds][Pictures::bins],ends[Pictures::Kinds][Pictures::bins];
    static void say(const Ease &e,const Pictures &p,uint32_t sets) {
        const auto copy=[](uint32_t &to,uint32_t v) {Pictures::store(to,v);};
        copy(why,e.why);copy(row,e.on ? e.row:0);copy(beat,Pictures::read(p.beat));copy(need,e.needs()/1000);copy(alarms,e.alarms);copy(cost,Pictures::read(p.cost));copy(votes,sets);
        for (unsigned k=0;k<Pictures::Kinds;k++) for (unsigned i=0;i<Pictures::bins;i++) {copy(in[k][i],Pictures::read(p.in[k][i]));copy(ends[k][i],Pictures::read(p.ends[k][i]));}
    }
};
} // namespace m7
