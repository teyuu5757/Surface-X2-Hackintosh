// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A lower clock of the GPU for pictures that need little of it, as long as they come steadily: a film, a moving wallpaper. Without this the rule (GpuScale.h) has the highest row as soon as the
// GPU is busy for 15 % of the time. On the lit lock screen that is 1350 MHz for 100 pictures a second of 2.8 ms each, with 8.35 ms from one refresh to the next (measured, 27.3-1.1.4).
//
// debug.surface_gpu_ease, 0 after every start: off, and the rule is as it was. 30 to 160: how many percent of a refresh the work for the slowest picture of the last seconds may take. More than 100 can
// be right, for most pictures wait for the panel anyway (93 percent of them there): how much is for the machine to show. What counts is the
// whole work between the end of one picture and that of the next, not the longest job: one job of 3.2 ms in three seconds was enough to hold the highest row in the try before this one
// (debug.surface_gpu_desk, 27.3-1.1.0 to 1.1.4), and a mean says nothing of the picture that comes late.
//
//   Down    only while no program has given the GPU a job for QUIET, after pictures have come steadily for WAIT, and then one row each STEP, as far as the slowest picture of the last 6 to 8 seconds
//           takes no more than that percentage there.
//   Stay    while it takes more than that, but less than half of what the percentage leaves of the refresh, or a tenth of a refresh more. The clock does not follow each slower picture.
//   Up      to the highest row at once: a program's job, or a picture that takes longer still, also while it is being made.
//   Again   after WAIT. Who was sent up again within SOON of having come down waits twice as long the next time, up to LONGEST. So it does not go to and fro.
//
// Times are microseconds, clocks kHz. WORK is microseconds times kHz: the same at every row, as far as the GPU and not the memory is what it waits for.
#pragma once
#include <stdint.h>

namespace m7 {
// Each picture as the display's thread sees it end; the service's thread takes what has come since it asked last.
struct Pictures {
    static constexpr unsigned bins=8;
    static constexpr unsigned upTo[bins-1]={25,40,55,70,85,100,120};        // percent of a refresh
    uint64_t worst=0;                   // WORK of the largest since it was taken
    uint32_t count=0, from=0, last=0;   // FROM: how long the GPU had worked in all when the last one ended; LAST: when that was
    uint32_t alarm=0;                   // for the service's thread, which takes it
    uint32_t in[2][bins]={};            // how much of a refresh they took: at the rule's row, and at a lower one
    // From the service's thread: the clock, a refresh, the microseconds for one picture or 0, and whether the row is a lower one.
    uint32_t khz=0, beat=0, limit=0, eased=0;
    static uint32_t read(const uint32_t &v) {return __atomic_load_n(&v,__ATOMIC_ACQUIRE);}
    static void store(uint32_t &v,uint32_t to) {__atomic_store_n(&v,to,__ATOMIC_RELEASE);}
    void told(uint32_t clock,uint32_t refresh,uint32_t most,bool lower) {store(khz,clock);store(beat,refresh);store(limit,most);store(eased,lower);}
    // BUSY: how long the GPU has worked in all. True: it took too long, and the service's thread is to be woken. One alarm until that has been there.
    bool ended(uint32_t busy,uint32_t now) {
        const uint32_t us=busy-from,khz=read(this->khz),beat=read(this->beat),limit=read(this->limit),eased=read(this->eased)!=0;
        const bool first=!last || now-last>300000;      // after a pause it has more than this picture's work in it, or nobody knows
        __atomic_store_n(&from,busy,__ATOMIC_RELEASE);
        __atomic_store_n(&last,now ? now:1,__ATOMIC_RELEASE);
        if (first || !beat) return false;
        unsigned n=0;
        while (n<bins-1 && uint64_t(us)*100>=uint64_t(upTo[n])*beat) ++n;
        __atomic_add_fetch(&in[eased][n],1u,__ATOMIC_RELAXED);
        const uint64_t work=uint64_t(us)*khz;
        for (uint64_t most=__atomic_load_n(&worst,__ATOMIC_RELAXED);work>most && !__atomic_compare_exchange_n(&worst,&most,work,true,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED);) {}
        __atomic_add_fetch(&count,1u,__ATOMIC_RELEASE);
        return limit && us>limit && !__atomic_exchange_n(&alarm,1u,__ATOMIC_ACQ_REL);
    }
    // The one that is being made has taken too long already.
    bool overdue(uint32_t busy) {
        const uint32_t limit=read(this->limit);
        return limit && int32_t(busy-read(from))>int32_t(limit) && !__atomic_exchange_n(&alarm,1u,__ATOMIC_ACQ_REL);
    }
};
struct Ease {
    static constexpr unsigned least=30, highest=160, quiet=1500000, calm=2000000, step=300000, span=2000000, spans=4, soon=20000000, longest=64000000, pause=300000, room=10;
    enum Why : unsigned {Off,Program,Still,Waits,Down};
    struct Seen {
        unsigned wish,beat,alone;       // the switch; from one refresh to the next; since when no program has given the GPU a job
        unsigned count,last;            // pictures in all, and when the last one ended
        uint64_t worst;                 // the largest since the last look
        bool alarm;
    };
    bool on=false, steady=false;
    unsigned why=Off, row=0, since=0, moved=0, wait=calm, turned=0, seen=0;
    uint64_t peak[spans]={};
    unsigned limit=0;                   // for one picture, for the display's thread; 0: nobody is to call
    unsigned downs=0, alarms=0, steps=0;
    uint64_t spent=0;                   // microseconds below the rule's row

    void end(unsigned reason) {on=steady=false;why=reason;limit=0;for (uint64_t &p:peak) p=0;}
    // Microseconds that a picture may take before it is an alarm.
    static unsigned alarmAt(const Seen &s) {return unsigned(uint64_t(s.beat)*(s.wish<80 ? (100+s.wish)/2:s.wish+10)/100);}
    // After a window of WALL. TOP: what the rule wants and temperature and power allow. Returns the row to be at.
    unsigned look(const Seen &s,unsigned top,const unsigned *khz,unsigned now,unsigned wall) {
        if (on && row<top) spent+=wall;
        if (!s.wish || !s.beat || top<2) {end(Off);wait=calm;return top;}      // switched off and on again it begins anew
        if (s.alone<quiet) {end(Program);return top;}
        if (!s.last || now-s.last>pause) {end(Still);return top;}
        if (!steady) {steady=true;since=turned=now;seen=s.count;peak[0]=s.worst;why=Waits;return top;}
        if (now-turned>=span) {for (unsigned i=spans-1;i;--i) peak[i]=peak[i-1];peak[0]=0;turned=now;}
        if (peak[0]<s.worst) peak[0]=s.worst;
        if (s.alarm) {
            if (on) {
                ++alarms;
                wait=now-down<soon ? (wait<longest/2 ? wait*2:longest):calm;
            }
            on=false;limit=0;since=now;why=Waits;
            return top;
        }
        if (!on) {
            // Twenty pictures a second at the least: who sends one now and then is not steady.
            if (now-since<wait) return top;
            if (uint64_t(s.count-seen)*1000000<uint64_t(now-since)*20) {since=now;seen=s.count;return top;}
            on=true;row=top;moved=now-step;why=Down;++downs;
            down=now;was=top;
        }
        // The temperature or somebody else had it lower, and lets it go: not to stay where the slowest picture does not fit.
        if (row>=was && top>was) for (row=1;row<top && slowest()*100>uint64_t(khz[row])*s.beat*s.wish;) ++row;
        was=top;
        if (row>top) row=top;
        // One below has to have some room as well, for the work is not quite the same at every clock.
        if (row>1 && now-moved>=step && slowest()*(100+room)<=uint64_t(khz[row-1])*s.beat*s.wish) {--row;moved=now;++steps;}
        limit=row<top ? alarmAt(s):0;
        return row;
    }
    // For the journal: the clock in MHz at which the slowest picture would take the whole refresh.
    unsigned needs(unsigned beat) const {return beat ? unsigned(slowest()/beat/1000):0;}
private:
    unsigned down=0, was=0;             // since when it is on; the highest row at the last look
    uint64_t slowest() const {uint64_t most=0;for (const uint64_t p:peak) if (most<p) most=p;return most;}
};
// What "sysctl debug.surface_gpu_pictures" shows (SurfaceGPU.cpp): a copy from the service's last look, for the driver's own may go.
struct PictureNote {
    static inline uint32_t why,row,beat,need,alarms,votes,in[2][Pictures::bins];
    static void say(const Ease &e,const Pictures &p,uint32_t votes) {
        Pictures::store(why,e.why);Pictures::store(row,e.on ? e.row:0);Pictures::store(beat,Pictures::read(p.beat));Pictures::store(need,e.needs(Pictures::read(p.beat)));
        Pictures::store(alarms,e.alarms);Pictures::store(PictureNote::votes,votes);
        for (unsigned k=0;k<2;k++) for (unsigned i=0;i<Pictures::bins;i++) Pictures::store(in[k][i],Pictures::read(p.in[k][i]));
    }
};
} // namespace m7
