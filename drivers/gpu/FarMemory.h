// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The GPU and the memory behind its own caches: two things that Linux sets for this GPU and that no start of the Surface has set so far.
//
//   Cache     a share of the system cache (LLCC), which lies between everybody and the memory. Linux gives the GPU 7.5 MiB of it, and 512 KiB to the
//             GPU's walker of page tables. What the GPU reads and writes keeps its place there only under a share's number.
//   Prefetch  the GPU's SMMU fetches the next entries of the page tables ahead. Our tables have an entry for each 4 KiB.
//
// NOT IN USE (farAllowed). On 27.3-1.0.8 each of the two first tries, only looking and turning prefetch on, had the Surface stand still and start
// again by itself, without a word of why. Both touch the GPU's registers while it has no work, and may have found it without power; or a place here is
// not ours to touch. Until that is known every wish is refused, nothing is read or written, and the journal says so.
//
// Both are off at every start, and nothing here is read before root asks: debug.surface_gpu_cache (0 off, 1 the GPU's share, 2 the walker's too),
// debug.surface_gpu_prefetch (0, 1), debug.surface_gpu_far (a write looks, a read tells what was seen). The GPU's service thread does it, when the GPU
// has no work. Each write is read back; what does not take is undone and not tried again before the wish changes.
//
// Where the numbers are from. All read as specifications, for this chip: glymur.dtsi, which mahua.dtsi (this chip) leaves as it is in this.
//   the cache's places    glymur.dtsi, system-cache-controller@21800000, "qcom,glymur-llcc": the first bank 0x21800000, a write to all banks 0x20400000,
//                         and 0x20600000, where a bit reads 1 if it is 1 in every bank. drivers/audio/CacheShare.h has written the same two tables in
//                         all starts since 27.3-0.1.12, so they are ours and not the secure world's (measured). The places for turning a share on
//                         and the third window have not been touched on the Surface before.
//   the shares            llcc-qcom.c, glymur_data: LLCC_GPU, number 9, and LLCC_GPUHTW, number 11; the tables' layout is llcc_v6_reg_offset and
//                         _qcom_llcc_cfg_program_v6(), turning one on llcc_update_act_ctrl()
//   the GPU's registers   a8xx_gpu.c, a8xx_llc_activate(): GBIF_SCACHE_CNTL0 and 1, in Mesa's a6xx.xml at 0x3c01 and 0x3c02
//   the SMMU's            arm-smmu-qcom.c, qcom_smmu_actlr_client_of_match, "qcom,adreno" (the GPU's node has that name in both files): ACTLR of the
//                         GPU's context bank, PREFETCH_DEEP | CPRE | CMTLB. We have set another bit of that register in every start since 27.3-0.0.17.
#pragma once
#include <stdint.h>

namespace m7 {
// What root asks for, how it is (-1 refused), and what was seen last, in words.
inline char farText[400];
inline unsigned cacheWish=0, prefetchWish=0, farLook=0;
inline int cacheNow=0, prefetchNow=0;
constexpr bool farAllowed=false;
constexpr char farRefusal[]="refused, nothing was touched: on 27.3-1.0.8 looking and prefetch each restarted the machine";
// The answer to wishes while they are not allowed: -1 for what was asked for, 0 for what is off as it was.
inline void farRefuse(unsigned cache,unsigned prefetch) {
    __atomic_store_n(&cacheNow,cache ? -1:0,__ATOMIC_RELEASE);
    __atomic_store_n(&prefetchNow,prefetch ? -1:0,__ATOMIC_RELEASE);
}

// IO: far(place,offset) and far(place,offset,value) for the windows below, farOpen(), rd and wr for the GPU's registers counted in words, mmu(offset)
// and mmu(offset,value) for its SMMU, delay(us).
template<class IO> struct FarMemory {
    enum Place : unsigned {First,All,Every,Places};
    static constexpr uint64_t windows[Places]={0x21800000,0x20400000,0x20600000};
    static constexpr unsigned windowBytes=0x100000;
    struct Share {unsigned number,kib,priority;bool fixed,own;};
    static constexpr Share shares[2]={{9,7680,1,false,true},{11,512,1,true,false}};
    enum : unsigned {Info=0x64000,Status=0x6400c,Table=0x41000,Rules=0x42000,ShareBytes=64,ShareStep=0x1000,Turn=0,State=4,Clear=8};
    enum : unsigned {Trigger=1,Activate=1u<<1,Deactivate=2u<<1,IsOff=2,Done=1u<<4};
    enum : unsigned {Scache0=0x3c01,Scache1=0x3c02};
    enum : unsigned {Actlr=4,Ahead=3u<<8|1u<<1|1u};
    enum Why : unsigned {Fine,NoWindow,OtherCache,NotSetUp,NotOn,NotTaken,NotOff};

    IO &io;
    unsigned bank=0;                    // the GPU's context bank in its SMMU, in bytes
    bool opened=false, looked=false, known=false, knownActlr=false, ahead=false;
    unsigned level=0;                   // of the cache, as it is
    unsigned triedCache=0, triedPrefetch=0, lookedFor=0;
    unsigned why=Fine, mmuWhy=Fine;
    unsigned version=0, banks=0, table[3][4]{}, state[3]{}, scache[2]{}, before[2]{}, actlr=0, actlrBefore=0;

    explicit FarMemory(IO &board) : io(board) {}
    static constexpr unsigned first(unsigned scid) {return scid<<22|scid<<16|scid<<10|1u<<8;}
    static constexpr unsigned second(unsigned scid) {return scid<<24|scid<<18|scid<<12|scid<<6|scid;}

    bool open() {return opened || (opened=io.farOpen());}
    // Only reads. The shares of the processors (1), of the GPU and of its walker.
    bool look() {
        why=Fine;
        if (!open()) {why=NoWindow;return false;}
        version=io.far(First,Info);
        banks=io.far(First,Status)>>28;
        if (version>>24!=6 || !banks || banks>12) {why=OtherCache;return false;}
        constexpr unsigned numbers[3]={1,shares[0].number,shares[1].number};
        for (unsigned i=0;i<3;i++) {
            const unsigned at=Table+ShareBytes*numbers[i];
            table[i][0]=io.far(First,at);table[i][1]=io.far(First,at+8);table[i][2]=io.far(First,at+0x10);table[i][3]=io.far(First,at+0x14);
            state[i]=io.far(First,numbers[i]*ShareStep+State);
        }
        scache[0]=io.rd(Scache0);scache[1]=io.rd(Scache1);
        actlr=io.mmu(bank+Actlr);
        remember(actlr);
        if (!known) {before[0]=scache[0];before[1]=scache[1];known=true;}
        return looked=true;
    }
    // The GPU has no work. True when something was done or seen, for the journal.
    bool serve(unsigned wantCache,unsigned wantPrefetch,unsigned wantLook) {
        bool said=false;
        if (wantLook!=lookedFor) {lookedFor=wantLook;look();said=true;}
        if (wantCache!=triedCache) {triedCache=wantCache;setCache(wantCache);said=true;}
        if (wantPrefetch!=triedPrefetch) {triedPrefetch=wantPrefetch;setPrefetch(wantPrefetch);said=true;}
        return said;
    }
    // The GPU has lost its power and is back (Trial::turnipRevive): its registers are as after a reset, the cache's are not.
    void revived() {
        if (level) {level=0;triedCache=0;}
        if (ahead) {ahead=false;triedPrefetch=0;}
    }
    int cache() const {return why ? -1:int(level);}
    int prefetch() const {return mmuWhy ? -1:int(ahead);}

private:
    void remember(unsigned value) {if (!knownActlr) {actlrBefore=value;knownActlr=true;}}
    void setCache(unsigned want) {
        if (!look()) return;
        // Off first: no number is used while its share changes.
        io.wr(Scache0,before[0]);io.wr(Scache1,before[1]);
        if (io.rd(Scache0)!=before[0] || io.rd(Scache1)!=before[1]) {why=NotTaken;return;}
        for (unsigned i=2;i-->0;) if (level>i && want<=i) {
            if (!turn(shares[i].number,Deactivate)) {why=NotOff;return;}
            level=i;
        }
        for (unsigned i=0;i<2 && i<want;i++) if (level<=i) {
            if (!prepare(shares[i])) {why=NotSetUp;return;}
            if (!turn(shares[i].number,Activate)) {why=NotOn;return;}
            level=i+1;
        }
        if (!level) return;
        constexpr unsigned scid=shares[0].number;
        io.wr(Scache1,second(scid));io.wr(Scache0,first(scid));
        if (io.rd(Scache0)==first(scid) && io.rd(Scache1)==second(scid)) return;
        io.wr(Scache0,before[0]);io.wr(Scache1,before[1]);
        why=NotTaken;
    }
    void setPrefetch(bool want) {
        mmuWhy=Fine;
        const unsigned at=bank+Actlr, old=io.mmu(at);
        remember(old);
        const unsigned value=(old&~unsigned(Ahead))|(want ? unsigned(Ahead):actlrBefore&Ahead);
        io.mmu(at,value);
        actlr=io.mmu(at);
        if (actlr==value) {ahead=want;return;}
        io.mmu(at,old);
        mmuWhy=NotTaken;
    }
    unsigned lines(const Share &s) const {return s.kib*1024/banks>>6;}
    // A share that somebody has set up stays as it is.
    bool prepare(const Share &s) {
        const unsigned at=Table+ShareBytes*s.number, bit=1u<<s.number;
        if (io.far(First,at+0x14)) return true;
        io.far(All,at,0);
        io.far(All,at+8,0xfff);
        io.far(All,at+0x10,unsigned(s.fixed)<<8|s.priority<<12);
        io.far(All,at+0x14,lines(s));
        // The GPU's: what it writes goes by its number, also what may be cached elsewhere, and stale lines leave first. Both may take others' places.
        const auto rule=[&](unsigned offset,bool on) {
            const unsigned old=io.far(First,Rules+offset);
            io.far(All,Rules+offset,on ? old|bit:old&~bit);
        };
        rule(0x80,s.own);rule(0x88,s.own);rule(0x08,s.own);
        for (unsigned offset=0x10;offset<=0x38;offset+=8) rule(offset,false);
        rule(0x40,true);
        return io.far(First,at+0x14)==lines(s) && io.far(First,at+8)==0xfff && (io.far(First,Rules+0x40)&bit);
    }
    bool turn(unsigned number,unsigned how) {
        const unsigned at=number*ShareStep;
        io.far(All,at+Turn,how|Trigger);
        io.far(All,at+Turn,how);
        const unsigned wrong=how==Activate ? unsigned(IsOff):1u;
        bool done=false;
        for (unsigned i=0;i<200 && !(done=io.far(Every,at+State)&Done);i++) io.delay(5);
        bool good=false;
        for (unsigned i=0;done && i<200 && !(good=!(io.far(First,at+State)&wrong));i++) io.delay(5);
        io.far(All,at+Clear,1);
        return good;
    }
};
template<class IO> constexpr uint64_t FarMemory<IO>::windows[];
template<class IO> constexpr typename FarMemory<IO>::Share FarMemory<IO>::shares[];
} // namespace m7
