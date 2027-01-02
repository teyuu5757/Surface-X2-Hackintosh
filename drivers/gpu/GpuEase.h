// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The GPU's clock in the balanced mode: high when something needs it, for as long as it does, and low again at once. Without this the rule (GpuScale.h) has the highest row as soon as the GPU is busy for 15 %
// of 50 ms, and holds it for 1.5 s: a film in Safari has 1350 MHz all the time for 12 % of work, and the GPU takes 0.85 W; with 572 MHz it is busy for 15 %, takes 0.28 W, and nobody sees a difference
// (measured, 27.3-1.1.9).
//
// PICTURES. While they come, from whatever program, the clock is the lowest row at which they are in time. That is found by letting the last ones happen again at that row, one after the other (fits):
//   - a small one is on the panel at the same step as at the highest clock;
//   - a big one, more than a third of a refresh, may be there one step later if all of them are: then each still stands for as long as before. What must not be is that some are late and others not.
//     If there is a big one at every second step or more often, they count as small ones: then a late one is in the way of the next, and WindowServer makes fewer, which looks the same as a film;
//   - the GPU is busy for 60 % of the time at the most.
// The strict form, no picture later than at the highest clock, was tried in 27.3-1.1.8 and saved next to nothing: on the lock screen all the 30 big ones a second end just before their step in some starts.
// WORK is counted in microseconds of the highest clock as if all of it went with the clock. At a lower one it turns out to be less, for a part waits for the memory. So nothing is foretold for further than
// the next row, except where there is room in plenty, and at each row the pictures that were made there decide.
//
// UP. At once to the highest row: a picture that has taken more than any of the last ones; work that goes on without a rest; a program's job after a rest (GpuScale.h, lifts). It stays for 50 ms. If that
// comes again within a second it stays twice as long the next time, up to 1.5 s, so that the clock does not go to and fro. Then the pictures decide, and those that came meanwhile are among them.
//
// NO PICTURES. Calculating and the like: as before, but the highest row is held for 200 ms after the work and not for 1.5 s. A program's job after 150 ms without one brings it back by itself.
//
// debug.surface_gpu_ease: 0, the rule is as it was. 50 to 150: on, and how many percent of their time the pictures may take; 100 is what is said above. Only in the balanced mode. Times are
// microseconds, clocks kHz.
#pragma once
#include <stdint.h>

namespace m7 {
// Each picture as the display's thread sees it end. The service's thread reads the last ones.
struct Pictures {
    static constexpr unsigned bins=8, ring=64, breath=200;
    static constexpr uint32_t whole=1350000;
    static constexpr unsigned upTo[bins-1]={25,40,55,70,85,100,120};        // percent of a refresh
    // At the highest row that is allowed, at a lower one, and the same while programs have the GPU work, too.
    enum Kind : unsigned {Full,Low,FullShared,LowShared,Kinds};
    // START: when the GPU began on it; US: how long it took; WORK: that in microseconds of the highest clock; STEP: the panel's next step after its end, or 0; ROW: the one it was made at, 0: two of them.
    struct One {uint32_t start,us,work,step,row;};
    One ones[ring]={};
    uint32_t count=0, from=0, last=0;   // FROM: how long the GPU had worked in all when the last one ended; LAST: when that was
    uint32_t alarm=0;                   // for the service's thread, which takes it
    // For a GPU that switches itself off between two jobs (GpuOff.h). TIGHT: when a picture ended last that took more than TIGHTFROM percent of a refresh while they came at every step, or 0: then each time that
    // it has to wake counts, and it is better left on (offSteady). RESTS: 1, the service's thread wants to be woken for the first of them.
    static constexpr unsigned tightFrom=70;
    uint32_t tight=0, rests=0;
    uint32_t in[Kinds][bins]={};        // how much of a refresh the GPU worked for them
    uint32_t ends[Kinds][bins]={};      // how long before the panel's next step they ended, in eighths of a refresh
    // From the service's thread: the clock and the one before it, how long the GPU had worked when it changed; the row; a refresh; the kind; the longest of late, in WORK; whether they come less often than at
    // every second step.
    uint32_t khz=0, before=0, turned=0, row=0, beat=0, kind=0, usual=0, sparse=0;
    static uint32_t read(const uint32_t &v) {return __atomic_load_n(&v,__ATOMIC_ACQUIRE);}
    static void store(uint32_t &v,uint32_t to) {__atomic_store_n(&v,to,__ATOMIC_RELEASE);}
    void told(unsigned level,uint32_t clock,uint32_t busy,uint32_t refresh,Kind what,uint32_t longest,bool seldom) {
        if (clock!=khz) {store(before,khz ? khz:clock);store(turned,busy);store(khz,clock);}
        store(row,level);store(beat,refresh);store(kind,what);store(usual,longest);store(sparse,seldom);
    }
    uint32_t work(uint32_t busy) const {
        const uint32_t us=busy-from,now=read(khz),was=read(before),at=read(turned)-from;
        const uint64_t all=at && at<us ? uint64_t(at)*was+uint64_t(us-at)*now:uint64_t(us)*now;
        return uint32_t(all/whole);
    }
    // BUSY: how long the GPU has worked in all. LEFT: to the panel's next step, 0 if nobody knows. True: the service's thread is to be woken, for after the slow pictures of a film they come one at each
    // step now: something moves. Or for the first tight one.
    bool ended(uint32_t busy,uint32_t now,uint32_t left) {
        const uint32_t us=busy-from,mine=us<=0x3fffff ? work(busy):0,beat=read(this->beat),kind=read(this->kind),at=read(turned)-from;
        const uint32_t since=now-last;
        const bool first=!last || since>300000 || us>0x3fffff;       // after a pause it has more than this picture's work in it, or nobody knows
        store(from,busy);
        store(last,now ? now:1);
        if (first || !beat) return false;
        unsigned n=0;
        while (n<bins-1 && uint64_t(us)*100>=uint64_t(upTo[n])*beat) ++n;
        __atomic_add_fetch(&in[kind][n],1u,__ATOMIC_RELAXED);
        if (left>beat) left=0;
        if (left) {n=left*bins/beat;__atomic_add_fetch(&ends[kind][n<bins ? n:bins-1],1u,__ATOMIC_RELAXED);}
        ones[count%ring]={now-us,us,mine,left ? (now+left ? now+left:1):0,at && at<us ? 0:read(row)};
        __atomic_store_n(&count,count+1,__ATOMIC_RELEASE);
        const bool each=since*2<beat*3;
        bool wake=false;
        if (each && uint64_t(us)*100>=uint64_t(beat)*tightFrom) {
            store(tight,now ? now:1);
            wake=read(rests) && __atomic_exchange_n(&rests,0u,__ATOMIC_ACQ_REL);
        }
        return ((kind==Low || kind==LowShared) && read(sparse) && each && !__atomic_exchange_n(&alarm,1u,__ATOMIC_ACQ_REL)) || wake;
    }
    // The one that is being made is more than any of late: a fifth more than the longest, and more than a clock in the menu bar takes. True: the service's thread is to be woken; once until it has been there.
    bool overdue(uint32_t busy) {
        const uint32_t us=busy-from,kind=read(this->kind),most=read(usual)*6/5+300;
        if ((kind!=Low && kind!=LowShared) || us>0x3fffff || work(busy)<(most>1000 ? most:1000)) return false;
        return !__atomic_exchange_n(&alarm,1u,__ATOMIC_ACQ_REL);
    }
};
struct Ease {
    static constexpr unsigned least=50, highest=150, rows=9, lowest=3, most=32, newest=5;
    static constexpr unsigned brief=50000, longHold=1500000, soon=1000000;      // the highest row after a sign of need: at first, at the most, and how soon the next one makes it longer
    static constexpr unsigned after=200000;                                     // after work without pictures
    static constexpr unsigned past=500000, steady=300000, still=120000;         // pictures that count; since when there have to be three; and since when none means that they are over
    static constexpr unsigned busiest=60, big=35;                               // percent of the time; of a refresh
    static constexpr unsigned barFirst=1000000, barMost=16000000;
    enum Why : unsigned {Off,NoPictures,Calculates,Called,Lifted,Works,Fits};
    struct Seen {
        unsigned wish,beat;             // the switch; from one step of the panel to the next
        unsigned now,wall,worked;       // the window that ends now, and how long the GPU worked in it
        bool over,lift,rouse,alarm;     // whether it is a whole one; a program's job after a rest; much work in one that is not over; a picture that takes more than any of late
    };
    bool on=false;
    unsigned why=Off, base=0, until=0, hold=brief, called=0;
    unsigned bar[rows+1]={}, barFor[rows+1]={};
    unsigned calls=0, lifts=0, raised=0, lowered=0, streams=0;
    uint64_t low=0;                     // microseconds below the highest row while pictures came

    // TOP: the highest row that temperature, power and mode allow. RULED: what the rule of GpuScale.h says, which goes on beside this one. LEVEL: the row that is set.
    unsigned look(const Seen &s,const Pictures &p,unsigned top,unsigned ruled,unsigned level,const unsigned *khz) {
        if (!s.wish || !s.beat || top<=lowest) {stop(Off);return ruled;}
        const unsigned now=s.now;
        gather(p,now);
        const bool pictures=n>=3 && now-(w[n-1].start+w[n-1].us)<still && now-w[n-3].start<steady;
        if (pictures && level<top) low+=s.wall;
        if (s.alarm || s.lift || s.rouse) return call(s.alarm ? Called:s.lift ? Lifted:Works,now,top);
        // More than the pictures have: somebody calculates beside them, or has begun after them.
        if (on && s.over && !until && level<top && busy(s,busiest+10)) return call(Works,now,top);
        if (until && int(now-until)<0) {if (!pictures && s.over && busy(s,15)) until=now+after;return top;}
        until=0;
        if (!pictures) {
            if (on) {on=false;why=NoPictures;}
            if (!s.over) return level;
            // Work without pictures: whoever calculates finds the highest clock, and it waits for him a little.
            if (busy(s,15)) {until=now+after;why=Calculates;return top;}
            why=NoPictures;
            const uint64_t need=uint64_t(khz[level<=top ? level:top])*(s.worked<s.wall ? s.worked:s.wall)/(s.wall ? s.wall:1)*2;
            unsigned want=1;
            while (want<top && khz[want]<need) ++want;
            return want;
        }
        if (!on) {
            on=true;++streams;
            for (unsigned i=0;i<=rows;i++) bar[i]=barFor[i]=0;
            base=pick(s,top,khz,lowest);turned=now;seen=p.count;per=0;
        }
        why=Fits;
        if (base>top) base=top;
        if (!fits(s,base,top,khz,100) || fewer(p,now)) {
            if (base<top) {
                // It did not do. Not there again for a while, unless there is much less to do then.
                barFor[base]=barFor[base] ? (barFor[base]<barMost ? barFor[base]*2:barMost):barFirst;
                bar[base]=now+barFor[base] ? now+barFor[base]:1;
                move(pick(s,top,khz,base+1),p,now);++raised;
            }
        } else if (base>lowest && !fading() && (now-turned>=steady || (p.count-seen>=8 && now-turned>=150000))) {
            // One row further each time, for what it will give there is only guessed. If there is room in plenty, at once as far as there is.
            unsigned to=base;
            if (fits(s,base-1,top,khz,100) && (free(base-1,now) || fits(s,base-1,top,khz,70))) to=base-1;
            while (to<base && to>lowest && fits(s,to-1,top,khz,70)) --to;
            if (to<base) {move(to,p,now);++lowered;}
        }
        return base;
    }
    // Whether a window that is not over yet has enough in it to go up. While pictures come their work alone is no sign, but work that goes on without a rest is.
    bool rouses(unsigned worked,unsigned wall,bool lower) const {return lower && (on ? worked>=20000 && uint64_t(worked)*10>=uint64_t(wall)*9:worked>=5000);}
    void stop(unsigned reason) {on=false;why=reason;until=0;hold=brief;called=0;}
    // As at the start. Not by an empty one of these: that would be a kilobyte on the stack.
    void clear() {stop(Off);base=calls=lifts=raised=lowered=streams=n=0;low=0;}
    // The longest of the last pictures in WORK, and whether they come less often than at every second step; for Pictures.
    unsigned longest() const {unsigned m=0;for (unsigned i=0;i<n;i++) if (m<w[i].work) m=w[i].work;return m;}
    bool seldom(unsigned beat) const {return n>=4 && uint64_t(w[n-1].start-w[0].start)*2>=uint64_t(n-1)*beat*5;}
private:
    Pictures::One w[most]={};           // the last ones, the oldest first
    unsigned n=0;                       // how many they are
    unsigned turned=0, seen=0, per=0;   // since when it is at BASE, and how many pictures there had been; how many a second there were before the last step down, for fewer(), 0: it has nothing to look for
    static bool busy(const Seen &s,unsigned percent) {return uint64_t(s.worked)*100>=uint64_t(s.wall)*percent;}
    bool free(unsigned row,unsigned now) {if (bar[row] && int(now-bar[row])>=0) bar[row]=0;return !bar[row];}
    unsigned call(unsigned reason,unsigned now,unsigned top) {
        // A program's job after a rest is one window, as often as it comes: who wants more shows it in that. The others stay longer each time; within the time of the last one it is the same.
        unsigned stay=brief;
        if (reason!=Lifted) {
            if (!called || now-called>soon+hold) hold=brief;
            else if (now-called>hold) hold=hold<longHold/2 ? hold*2:longHold;
            called=now ? now:1;stay=hold;
        }
        if (!until || int(now+stay-until)>0) until=now+stay ? now+stay:1;
        why=reason;
        ++(reason==Lifted ? lifts:calls);
        return top;
    }
    void gather(const Pictures &p,unsigned now) {
        const unsigned all=Pictures::read(p.count);
        n=0;
        for (unsigned i=all<most ? 0:all-most;i!=all;i++) {
            const auto one=p.ones[i%Pictures::ring];
            if (now-one.start<past) w[n++]=one;
        }
    }
    void move(unsigned to,const Pictures &p,unsigned now) {
        if (to==base) return;
        per=to<base ? rate(base):0;
        base=to;turned=now;seen=p.count;
    }
    // WindowServer leaves a picture out when the GPU is not done with the last one, and that cannot be foretold. So for a second after each step down: are there clearly fewer? And while the last six came
    // more slowly it does not go further down, for fewer pictures also look like less to do.
    bool fading() const {return per && n>=6 && uint64_t(per)*(w[n-1].start-w[n-6].start)*7>uint64_t(5000000)*8;}
    bool fewer(const Pictures &p,unsigned now) {
        const unsigned t=now-turned;
        if (!per || base==0 || t>1000000) {per=0;return false;}
        if (uint64_t(p.count-seen+2)*1000000*100>=uint64_t(per)*t*93) return false;
        per=0;
        return true;
    }
    // How many a second, the last ones without a break that were made there.
    unsigned rate(unsigned row) const {
        unsigned k=0;
        while (k<n && w[n-1-k].row==row) ++k;
        const unsigned span=k>=6 ? w[n-1].start-w[n-k].start:0;
        return span ? (k-1)*1000000u/span:0;
    }
    unsigned pick(const Seen &s,unsigned top,const unsigned *khz,unsigned from) const {
        unsigned r=from;
        while (r<top && !fits(s,r,top,khz,100)) ++r;
        return r;
    }
    // The last pictures once more, at ROW and at the highest. PART: how many percent of what is allowed.
    // The very last ones alone as well, for what has just begun must not disappear among what was before.
    bool fits(const Seen &s,unsigned row,unsigned top,const unsigned *khz,unsigned part) const {
        return again(s,row,top,khz,part,0) && (n<=newest || again(s,row,top,khz,part,n-newest));
    }
    bool again(const Seen &s,unsigned row,unsigned top,const unsigned *khz,unsigned part,unsigned first) const {
        const unsigned limit=s.wish*part/100;
        uint64_t sum=0;
        int64_t here=0,there=0;         // when the GPU is done with the one before, from the start of the first
        unsigned bigs=0,firstBig=0,lastBig=0;
        for (unsigned i=first;i<n;i++) if (uint64_t(w[i].work)*100>=uint64_t(s.beat)*big) {if (!bigs++) firstBig=w[i].start;lastBig=w[i].start;}
        const bool dense=bigs>1 && uint64_t(lastBig-firstBig)*10<uint64_t(bigs-1)*s.beat*25;
        unsigned late=0,uneven=0,small=0;
        int was=-1;
        for (unsigned i=first;i<n;i++) {
            const unsigned work=w[i].work,mine=unsigned(uint64_t(work)*khz[rows]/khz[row]*100/(limit ? limit:1)),best=unsigned(uint64_t(work)*khz[rows]/khz[top]);
            const int64_t start=int64_t(w[i].start-w[first].start);
            const bool waits=i>first && int(w[i].start-(w[i-1].start+w[i-1].us))<int(Pictures::breath);
            // WindowServer leaves a small one out when the GPU is not done with the one before it.
            const bool held=!waits && here>start && there<=start;
            here=(waits || here>start ? here:start)+mine;
            there=(waits || there>start ? there:start)+best;
            sum+=mine;
            const int64_t origin=w[i].step ? int64_t(int(w[i].step-w[first].start)):start;
            const int later=int(steps(here-origin,s.beat)-steps(there-origin,s.beat));
            if (uint64_t(work)*100>=uint64_t(s.beat)*big && !dense) {
                if (later>1) return false;
                uneven+=was>=0 && later!=was;was=later;
            } else {++small;late+=later>0 || held;}
        }
        const unsigned m=n-first,span=w[n-1].start+w[n-1].us-w[first].start,gap=m>1 ? (w[n-1].start-w[first].start)/(m-1):0;
        if (row<top && sum*100>uint64_t(gap>w[n-1].us ? span+gap-w[n-1].us:span)*busiest) return false;
        return row>=top || (late<=small/32 && uneven<=bigs/16);
    }
    static int64_t steps(int64_t t,unsigned beat) {return t>=0 ? t/beat:-((-t+beat-1)/beat);}
};
// What "sysctl debug.surface_gpu_pictures" shows (SurfaceGPU.cpp): a copy from the service's last look, for the driver's own may go.
struct PictureNote {
    // Of the jobs that lifted the clock: how many; how long after the job was handed in the service's thread was at it, and until the GPU's firmware had answered, in microseconds, in all and at the most.
    static inline uint32_t lifted,seen,seenMost,set,setMost;
    static void lift(uint32_t at,uint32_t done) {
        const auto add=[](uint32_t &sum,uint32_t &most,uint32_t us) {Pictures::store(sum,Pictures::read(sum)+us);if (Pictures::read(most)<us) Pictures::store(most,us);};
        Pictures::store(lifted,Pictures::read(lifted)+1);add(seen,seenMost,at);add(set,setMost,done);
    }
    static inline uint32_t why,row,base,beat,hold,calls,lifts,raised,lowered,streams,low,votes,vote,voteMost,in[Pictures::Kinds][Pictures::bins],ends[Pictures::Kinds][Pictures::bins];
    // ROW: that is set; SETS: how often one was; US, LONGEST: how long the GPU's firmware took to answer, the last time and at the most.
    static void say(const Ease &e,const Pictures &p,uint32_t level,uint32_t sets,uint32_t us,uint32_t longest) {
        const auto copy=[](uint32_t &to,uint32_t v) {Pictures::store(to,v);};
        copy(why,e.why);copy(row,level);copy(base,e.on ? e.base:0);copy(beat,Pictures::read(p.beat));copy(hold,e.hold/1000);copy(calls,e.calls);copy(lifts,e.lifts);copy(raised,e.raised);
        copy(lowered,e.lowered);copy(streams,e.streams);copy(low,uint32_t(e.low/1000));copy(votes,sets);copy(vote,us);copy(voteMost,longest);
        for (unsigned k=0;k<Pictures::Kinds;k++) for (unsigned i=0;i<Pictures::bins;i++) {copy(in[k][i],Pictures::read(p.in[k][i]));copy(ends[k][i],Pictures::read(p.ends[k][i]));}
    }
};
} // namespace m7
