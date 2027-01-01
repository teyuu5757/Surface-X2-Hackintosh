// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The GPU and the memory behind its own caches: two things that Linux sets for this GPU and that no start of the Surface has set so far.
//
//   Cache     a share of the system cache (LLCC), which lies between everybody and the memory. Linux gives the GPU 7.5 MiB of it, and 512 KiB to the
//             GPU's walker of page tables. What the GPU reads and writes keeps its place there only under a share's number.
//   Prefetch  the GPU's SMMU fetches the next entries of the page tables ahead. Our tables have an entry for each 4 KiB.
//
// Both are off at every start, and nothing here is read or written before root asks. The GPU's service thread does it, when the GPU has no work.
//
// One step at a time. Linux sets all of this, but nobody has on a Surface, and a place that is not ours to touch ends in a restart without a word. So
// root has each place read by its number (steps, below) with debug.surface_gpu_far=N, one register for a number, and the journal has the step on the disk
// before the register is touched: after such a restart its last line names the one. What the disk did not take is not done. The switches,
// debug.surface_gpu_cache (0 off, 1 the GPU's share, 2 the walker's too) and debug.surface_gpu_prefetch (0, 1), refuse until the places on their way
// have been read in this start, and say in the same manner what they are about to write.
//
// Linux only writes the GPU's SCACHE registers on this family of GPUs, and so does the switch; the steps that read them come last, and no switch asks
// for them. The restarts of 27.3-1.0.8 to 1.0.10 had nothing to do with any place here: see io, below.
//
// Where the numbers are from. All read as specifications, for this chip: glymur.dtsi, which mahua.dtsi (this chip) leaves as it is in this.
//   the cache's places    glymur.dtsi, system-cache-controller@21800000, "qcom,glymur-llcc": the first bank 0x21800000, all banks 0x20400000, and
//                         0x20600000, where a bit reads 1 if it is 1 in every bank. drivers/audio/CacheShare.h has read the version, the number of banks
//                         and the table of shares by the first bank, and written the two tables by the second window, in all starts since 27.3-0.1.12
//                         (measured). A share's state is read where Linux reads it, in the second and the third window, never in a bank; no start has
//                         read that yet.
//   the shares            llcc-qcom.c, glymur_data: LLCC_GPU, number 9, and LLCC_GPUHTW, number 11; the tables' layout is llcc_v6_reg_offset and
//                         _qcom_llcc_cfg_program_v6(), turning one on llcc_update_act_ctrl()
//   the GPU's registers   a8xx_gpu.c, a8xx_llc_activate(): GBIF_SCACHE_CNTL0 and 1, in Mesa's a6xx.xml at 0x3c01 and 0x3c02
//   the SMMU's            arm-smmu-qcom.c, qcom_smmu_actlr_client_of_match, "qcom,adreno" (the GPU's node has that name in both files): ACTLR of the
//                         GPU's context bank, PREFETCH_DEEP | CPRE | CMTLB. We have set another bit of that register in every start since 27.3-0.0.17.
#pragma once
#include <stdint.h>

namespace m7 {
// What root asks for, how it is (-1 refused), and what was done last, in words. farLook: a count in the upper bits, so that the same step can be asked
// for again, and the step's number in the lower eight.
inline char farText[400];
inline unsigned cacheWish=0, prefetchWish=0, farLook=0;
inline int cacheNow=0, prefetchNow=0;

// The number of a step as root writes it, 1 to 99, or 0 for anything else.
constexpr unsigned farNumber(const char *text) {
    unsigned number=0, digits=0;
    for (;*text>='0' && *text<='9';text++,digits++) number=number*10+unsigned(*text-'0');
    return digits && digits<3 && !*text ? number:0;
}

// IO: far(place,offset) and far(place,offset,value) for the windows below, farOpen(), rd and wr for the GPU's registers counted in words, mmu(offset)
// and mmu(offset,value) for its SMMU, delay(us), and next(words,number), which returns when that is on the disk, or false when it is not.
template<class IO> struct FarMemory {
    enum Place : unsigned {First,All,Every,Places,Mmu,Gpu};
    static constexpr uint64_t windows[Places]={0x21800000,0x20400000,0x20600000};
    static constexpr unsigned windowBytes=0x100000;
    struct Share {unsigned number,kib,priority;bool fixed,own;};
    static constexpr Share shares[2]={{9,7680,1,false,true},{11,512,1,true,false}};
    enum : unsigned {Info=0x64000,Status=0x6400c,Table=0x41000,Rules=0x42000,ShareBytes=64,ShareStep=0x1000,Turn=0,State=4,Clear=8};
    enum : unsigned {Trigger=1,Activate=1u<<1,Deactivate=2u<<1,IsOff=2,Done=1u<<4};
    enum : unsigned {Gbif=0x3c00,Scache0=0x3c01,Scache1=0x3c02};
    enum : unsigned {Actlr=4,Ahead=3u<<8|1u<<1|1u};
    enum Why : unsigned {Fine,NoWindow,OtherCache,NotSetUp,NotOn,NotTaken,NotOff,NotRead,NoStep,NotSaid};

    // debug.surface_gpu_far=N reads the N-th of these, counted from 1, and nothing else: what is surely ours first, the suspects last.
    struct Step {unsigned place,at;const char *name;};
    static constexpr Step steps[]={
        {Mmu,Actlr,"the SMMU's ACTLR"},
        {First,Info,"the cache's version, first bank"},
        {First,Status,"how many banks"},
        {First,Table+ShareBytes*9+0x14,"size of the GPU's share"},
        {First,Table+ShareBytes*11+0x14,"size of its walker's share"},
        {All,Info,"the cache's version, second window"},
        {All,9*ShareStep+State,"state of the GPU's share, second window"},
        {Every,9*ShareStep+State,"state of the GPU's share, third window"},
        {All,11*ShareStep+State,"state of its walker's share, second window"},
        {Every,11*ShareStep+State,"state of its walker's share, third window"},
        {Gpu,Gbif,"the GPU's 3c00"},
        {Gpu,Scache0,"the GPU's 3c01"},
        {Gpu,Scache1,"the GPU's 3c02"},
        // The processors' share, number 1: Linux sets it up as large as the GPU's and turns it on at its start. Whether the Surface's firmware does so
        // nobody has looked. Only to know it: nothing here writes to it.
        {First,Table+ShareBytes*1+0x14,"size of the processors' share"},
        {All,1*ShareStep+State,"state of the processors' share, second window"}};
    static constexpr unsigned count=sizeof(steps)/sizeof(steps[0]);
    static constexpr unsigned prefetchNeeds=1, cacheNeeds=0x3fe;      // bit n: step n+1

    // All of this is zero at first. The device it is a part of is made of zeroed memory and no constructor runs (SurfaceGPU::worker), so a reference here
    // would be null: 27.3-1.0.8 to 1.0.10 had one, and every wish ended the kernel before anything was touched.
    IO *io=nullptr;                     // whose registers; serve() says it each time
    unsigned bank=0;                    // the GPU's context bank in its SMMU, in bytes
    bool opened=false, ahead=false, numbered=false, knownActlr=false;
    unsigned level=0;                   // of the cache, as it is
    unsigned triedCache=0, triedPrefetch=0, lookedFor=0;
    unsigned why=Fine, mmuWhy=Fine, stepWhy=Fine;
    unsigned seen=0, step=0, value[count]{}, actlr=0, actlrBefore=0;

    static constexpr unsigned first(unsigned scid) {return scid<<22|scid<<16|scid<<10|1u<<8;}
    static constexpr unsigned second(unsigned scid) {return scid<<24|scid<<18|scid<<12|scid<<6|scid;}

    // The GPU has no work. True when something was asked for, for the journal.
    bool serve(IO &board,unsigned wantCache,unsigned wantPrefetch,unsigned wantLook) {
        io=&board;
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
        if (s.place<Places && !opened && !(opened=io->farOpen())) {stepWhy=NoWindow;return;}
        if (!io->next(s.name,n)) {stepWhy=NotSaid;return;}
        value[n-1]=s.place==Mmu ? io->mmu(bank+s.at):s.place==Gpu ? io->rd(s.at):io->far(s.place,s.at);
        seen|=1u<<(n-1);
    }
    void setCache(unsigned want) {
        why=Fine;
        if (!want && !level) return;
        if ((seen&cacheNeeds)!=cacheNeeds) {why=NotRead;return;}
        const unsigned banks=value[2]>>28;
        if (value[1]>>24!=6 || !banks || banks>12) {why=OtherCache;return;}
        // First the GPU uses no number, as none may be in use while its share changes. Zero is taken for what the registers have after a reset: nobody
        // reads them, so this is not known.
        if (numbered) {
            io->next("the GPU uses no number",0);        // the way back is open also when the journal is full: all of it has been written in this start
            io->wr(Scache0,0);io->wr(Scache1,0);
            numbered=false;
        }
        for (unsigned i=2;i-->0;) if (level>i && want<=i) {
            io->next("a share is turned off",shares[i].number);
            if (!turn(shares[i].number,Deactivate)) {why=NotOff;return;}
            level=i;
        }
        for (unsigned i=0;i<2 && i<want;i++) if (level<=i) {
            if (!io->next("a share is set up",shares[i].number)) {why=NotSaid;return;}
            if (!prepare(shares[i],shares[i].kib*1024/banks>>6)) {why=NotSetUp;return;}
            if (!io->next("a share is turned on",shares[i].number)) {why=NotSaid;return;}
            if (!turn(shares[i].number,Activate)) {why=NotOn;return;}
            level=i+1;
        }
        if (!level) return;
        constexpr unsigned scid=shares[0].number;
        if (!io->next("the GPU uses its number",scid)) {why=NotSaid;return;}
        io->wr(Scache1,second(scid));io->wr(Scache0,first(scid));
        numbered=true;
    }
    void setPrefetch(bool want) {
        mmuWhy=Fine;
        if (!want && !ahead) return;
        if (!(seen&prefetchNeeds)) {mmuWhy=NotRead;return;}
        const unsigned at=bank+Actlr, old=io->mmu(at);
        // What was there first. After a recovery of the GPU the SMMU may still have our bits, and they are not what to go back to.
        if (want && !knownActlr) {actlrBefore=old;knownActlr=true;}
        const unsigned now=(old&~unsigned(Ahead))|(want ? unsigned(Ahead):actlrBefore&Ahead);
        if (!io->next(want ? "ACTLR with prefetch":"ACTLR as it was",now) && want) {mmuWhy=NotSaid;return;}
        io->mmu(at,now);
        actlr=io->mmu(at);
        if (actlr==now) {ahead=want;return;}
        io->mmu(at,old);
        mmuWhy=NotTaken;
    }
    // A share that somebody has set up stays as it is.
    bool prepare(const Share &s,unsigned lines) {
        const unsigned at=Table+ShareBytes*s.number, bit=1u<<s.number;
        if (io->far(First,at+0x14)) return true;
        io->far(All,at,0);
        io->far(All,at+8,0xfff);
        io->far(All,at+0x10,unsigned(s.fixed)<<8|s.priority<<12);
        io->far(All,at+0x14,lines);
        // The GPU's: what it writes goes by its number, also what may be cached elsewhere, and stale lines leave first. Both may take others' places.
        const auto rule=[&](unsigned offset,bool on) {
            const unsigned old=io->far(All,Rules+offset);
            io->far(All,Rules+offset,on ? old|bit:old&~bit);
        };
        rule(0x80,s.own);rule(0x88,s.own);rule(0x08,s.own);
        for (unsigned offset=0x10;offset<=0x38;offset+=8) rule(offset,false);
        rule(0x40,true);
        return io->far(First,at+0x14)==lines && (io->far(All,Rules+0x40)&bit);
    }
    bool turn(unsigned number,unsigned how) {
        const unsigned at=number*ShareStep;
        io->far(All,at+Turn,how|Trigger);
        io->far(All,at+Turn,how);
        const unsigned wrong=how==Activate ? unsigned(IsOff):1u;
        bool done=false;
        for (unsigned i=0;i<200 && !(done=io->far(Every,at+State)&Done);i++) io->delay(5);
        bool good=false;
        for (unsigned i=0;done && i<200 && !(good=!(io->far(All,at+State)&wrong));i++) io->delay(5);
        io->far(All,at+Clear,1);
        return good;
    }
};
template<class IO> constexpr uint64_t FarMemory<IO>::windows[];
template<class IO> constexpr typename FarMemory<IO>::Share FarMemory<IO>::shares[];
template<class IO> constexpr typename FarMemory<IO>::Step FarMemory<IO>::steps[];
} // namespace m7
