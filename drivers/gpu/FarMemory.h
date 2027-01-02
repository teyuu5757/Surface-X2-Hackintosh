// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The GPU and the memory behind its own caches: two things that Linux sets for this GPU and that no start of the Surface has set so far.
//
//   Cache     a share of the system cache (LLCC), which lies between everybody and the memory. Linux gives the GPU 7.5 MiB of it, and 512 KiB to the
//             GPU's walker of page tables. What the GPU reads and writes keeps its place there only under a share's number.
//   Prefetch  the GPU's SMMU fetches the next entries of the page tables ahead. Our tables have an entry for each 4 KiB.
//
// The cache is on since 27.3-1.0.15, with both shares: from when the journal is on the disk, and as soon as the GPU has no work then. The start argument
// surface_gpu_cache=0 leaves it off (1: without the walker's share). The prefetch is off at every start; it made nothing faster. The GPU's service thread
// does all of it.
//
// The cache's tables belong to the platform's driver, which has one lock for everybody who has a share (platform/SystemCache.h, 27.3-1.0.15). Here it is
// only asked, and tells us each register before it writes it.
//
// One step at a time. Linux sets all of this, but nobody has on a Surface, and a place that is not ours to touch ends in a restart without a word. So
// root has each place read by its number (steps, below) with debug.surface_gpu_far=N, one register or one share for a number, and the journal has the
// step on the disk before it is touched: after such a restart its last line names the one. What the disk did not take is not done. The switches,
// debug.surface_gpu_cache (0 off, 1 the GPU's share, 2 the walker's too) and debug.surface_gpu_prefetch (0, 1), say in the same manner what they are about
// to write. That for the cache looks at the two shares first, if nobody has in this start; that for the prefetch refuses until step 1 was asked for.
//
// Linux only writes the GPU's SCACHE registers on this family of GPUs, and so does the switch; the steps that read them come last, and no switch asks
// for them. The restarts of 27.3-1.0.8 to 1.0.10 had nothing to do with any place here: see io, below.
//
// Where the numbers are from. All read as specifications, for this chip: glymur.dtsi, which mahua.dtsi (this chip) leaves as it is in this.
//   the cache and its shares   platform/SystemCache.h says it; the numbers 9 and 11 are LLCC_GPU and LLCC_GPUHTW there
//   the GPU's registers   a8xx_gpu.c, a8xx_llc_activate(): GBIF_SCACHE_CNTL0 and 1, in Mesa's a6xx.xml at 0x3c01 and 0x3c02
//   the SMMU's            arm-smmu-qcom.c, qcom_smmu_actlr_client_of_match, "qcom,adreno" (the GPU's node has that name in both files): ACTLR of the
//                         GPU's context bank, PREFETCH_DEEP | CPRE | CMTLB. We have set another bit of that register in every start since 27.3-0.0.17.
#pragma once
#include <stdint.h>
#include "../../platform/SystemCache.h"

namespace m7 {
// What root asks for, how it is (-1 refused), and what was done last, in words. farLook: a count in the upper bits, so that the same step can be asked
// for again, and the step's number in the lower eight.
inline char farText[400];
inline unsigned cacheWish=2, prefetchWish=0, farLook=0;
inline int cacheNow=0, prefetchNow=0;

// The number of a step as root writes it, 1 to 99, or 0 for anything else.
constexpr unsigned farNumber(const char *text) {
    unsigned number=0, digits=0;
    for (;*text>='0' && *text<='9';text++,digits++) number=number*10+unsigned(*text-'0');
    return digits && digits<3 && !*text ? number:0;
}

// IO: cache(what,number,ask) for the platform's driver, false when it is not there; rd and wr for the GPU's registers counted in words, mmu(offset) and
// mmu(offset,value) for its SMMU, and next(words,number), which returns when that is on the disk, or false when it is not.
template<class IO> struct FarMemory {
    using Ask=surface6::CacheAsk;
    enum Place : unsigned {Cache,Mmu,Gpu};
    static constexpr unsigned shares[2]={9,11};         // the GPU's, its walker's
    enum : unsigned {Gbif=0x3c00,Scache0=0x3c01,Scache1=0x3c02};
    enum : unsigned {Actlr=4,Ahead=3u<<8|1u<<1|1u};
    enum Why : unsigned {Fine,NoWindow,OtherCache,NotSetUp,NotOn,NotTaken,NotOff,NotRead,NoStep,NotSaid};

    // debug.surface_gpu_far=N reads the N-th of these, counted from 1, and nothing else. Of a share: its size in lines for each bank, 0 when nobody has
    // set it up, and its state, bit 0 on and bit 1 off.
    struct Step {unsigned place,at;const char *name;};
    static constexpr Step steps[]={
        {Mmu,Actlr,"the SMMU's ACTLR"},
        {Cache,shares[0],"the GPU's share"},
        {Cache,shares[1],"its walker's share"},
        {Cache,1,"the processors' share"},              // these two only to know them: nothing here changes them
        {Cache,12,"the sound processor's share"},
        {Gpu,Gbif,"the GPU's 3c00"},
        {Gpu,Scache0,"the GPU's 3c01"},
        {Gpu,Scache1,"the GPU's 3c02"}};
    static constexpr unsigned count=sizeof(steps)/sizeof(steps[0]);
    static constexpr unsigned prefetchNeeds=1, cacheNeeds=6;      // bit n: step n+1

    // All of this is zero at first. The device it is a part of is made of zeroed memory and no constructor runs (SurfaceGPU::worker), so a reference here
    // would be null: 27.3-1.0.8 to 1.0.10 had one, and every wish ended the kernel before anything was touched.
    IO *io=nullptr;                     // whose registers; serve() says it each time
    unsigned bank=0;                    // the GPU's context bank in its SMMU, in bytes
    bool begun=false, ahead=false, numbered=false, knownActlr=false;
    bool gave=false, aheadOnce=false;   // it has been done in this start: after a recovery it is done again whatever the journal says
    unsigned level=0;                   // of the cache, as it is
    unsigned triedCache=0, triedPrefetch=0, lookedFor=0;
    unsigned why=Fine, mmuWhy=Fine, stepWhy=Fine;
    unsigned seen=0, step=0, value[count]{}, state[count]{}, actlr=0, actlrBefore=0;

    static constexpr unsigned first(unsigned scid) {return scid<<22|scid<<16|scid<<10|1u<<8;}
    static constexpr unsigned second(unsigned scid) {return scid<<24|scid<<18|scid<<12|scid<<6|scid;}

    // The GPU has no work. True when something was asked for, for the journal.
    bool serve(IO &board,unsigned wantCache,unsigned wantPrefetch,unsigned wantLook) {
        io=&board;
        begun=true;
        bool said=false;
        if (wantLook!=lookedFor) {lookedFor=wantLook;take(wantLook&0xff);said=true;}
        if (wantCache!=triedCache) {triedCache=wantCache;setCache(wantCache);said=true;}
        if (wantPrefetch!=triedPrefetch) {triedPrefetch=wantPrefetch;setPrefetch(wantPrefetch);said=true;}
        return said;
    }
    // The GPU has lost its power and is back (Trial::turnipRevive): its registers are as after a reset, the cache's are not.
    void revived() {
        if (level) triedCache=0;
        numbered=false;
        if (ahead) {ahead=false;triedPrefetch=0;}
    }
    int cache() const {return why ? -1:int(level);}
    int prefetch() const {return mmuWhy ? -1:int(ahead);}

private:
    void take(unsigned n) {
        step=n;
        stepWhy=n && n<=count ? Fine:NoStep;
        if (stepWhy) return;
        const Step &s=steps[n-1];
        if (!io->next(s.name,n)) {stepWhy=NotSaid;return;}
        if (s.place==Cache) {
            Ask a{};
            stepWhy=reason(io->cache(Ask::Look,s.at,a),a,NoWindow);
            if (stepWhy) return;
            value[n-1]=a.size;state[n-1]=a.state;
        } else value[n-1]=s.place==Mmu ? io->mmu(bank+s.at):io->rd(s.at);
        seen|=1u<<(n-1);
    }
    void setCache(unsigned want) {
        why=Fine;
        if (!want && !level) return;
        for (unsigned n=1;n<=count;n++) if (cacheNeeds&~seen&1u<<(n-1)) {
            take(n);
            if (stepWhy) {why=stepWhy;return;}
        }
        // First the GPU uses no number, as none may be in use while its share changes. Zero is taken for what the registers have after a reset: nobody
        // reads them, so this is not known.
        if (numbered) {
            io->next("the GPU uses no number",0);        // the way back is open also when the journal is full: all of it has been written in this start
            io->wr(Scache0,0);io->wr(Scache1,0);
            numbered=false;
        }
        for (unsigned i=2;i-->0;) if (level>i && want<=i) {
            io->next("a share is turned off",shares[i]);
            if ((why=change(Ask::Off,shares[i],NotOff))) return;
            level=i;
        }
        for (unsigned i=0;i<2 && i<want;i++) if (level<=i) {
            if (!io->next("a share is set up",shares[i])) {why=NotSaid;return;}
            if ((why=change(Ask::SetUp,shares[i],NotSetUp))) return;
            if (!io->next("a share is turned on",shares[i])) {why=NotSaid;return;}
            if ((why=change(Ask::On,shares[i],NotOn))) return;
            level=i+1;
        }
        if (!level) return;
        constexpr unsigned scid=shares[0];
        // 27.3-1.1.18 lost its share with every recovery once the journal was full, and did not say so (measured, 2027-01-03).
        if (!io->next("the GPU uses its number",scid) && !gave) {why=NotSaid;return;}
        io->wr(Scache1,second(scid));io->wr(Scache0,first(scid));
        numbered=gave=true;
    }
    void setPrefetch(bool want) {
        mmuWhy=Fine;
        if (!want && !ahead) return;
        if (!(seen&prefetchNeeds)) {mmuWhy=NotRead;return;}
        const unsigned at=bank+Actlr, old=io->mmu(at);
        // What was there first. After a recovery of the GPU the SMMU may still have our bits, and they are not what to go back to.
        if (want && !knownActlr) {actlrBefore=old;knownActlr=true;}
        const unsigned now=(old&~unsigned(Ahead))|(want ? unsigned(Ahead):actlrBefore&Ahead);
        if (!io->next(want ? "ACTLR with prefetch":"ACTLR as it was",now) && want && !aheadOnce) {mmuWhy=NotSaid;return;}
        io->mmu(at,now);
        actlr=io->mmu(at);
        if (actlr==now) {ahead=want;aheadOnce|=want;return;}
        io->mmu(at,old);
        mmuWhy=NotTaken;
    }
    // Our word for the platform's: OTHERWISE for what has none of its own here.
    static unsigned reason(bool there,const Ask &a,unsigned otherwise) {
        return !there || a.why==Ask::NoWindow ? unsigned(NoWindow):!a.why ? unsigned(Fine):a.why==Ask::OtherCache ? unsigned(OtherCache):
            a.why==Ask::NotSaid ? unsigned(NotSaid):otherwise;
    }
    // Each register's place is on the disk before it is written. Not so on the way back, which has to be open also when the journal is full. The platform's
    // lock is held in here: nothing in it may ask for a share.
    unsigned change(Ask::What what,unsigned number,unsigned otherwise) {
        Ask a{};
        a.who=this;
        a.next=what==Ask::Off ? [](void *who,uint32_t at,uint32_t) {(void)static_cast<FarMemory *>(who)->io->next("the cache's",at);return true;}:
            [](void *who,uint32_t at,uint32_t) {return static_cast<FarMemory *>(who)->io->next("the cache's",at);};
        return reason(io->cache(what,number,a),a,otherwise);
    }
};
template<class IO> constexpr unsigned FarMemory<IO>::shares[];
template<class IO> constexpr typename FarMemory<IO>::Step FarMemory<IO>::steps[];
} // namespace m7
