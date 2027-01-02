// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.12, off after every start. The graphics part of the GPU (GX) switches itself off when it has had nothing to do for a while, between two pictures, and comes back with the next job: what Linux
// calls IFPC, and what a Mac's GPU does for nine tenths of the time at a light desktop. The GMU's firmware does all of it. It is asked to when it starts (feature 9 of its messages, with the time in
// ticks of 19.2 MHz), and as long as this driver does not ask for power (OOB, GpuTrial.h). The CP saves its registers by the lists in turnip/X285Lists.h. Read as specifications: Linux a6xx_gmu.c,
// a6xx_hfi.c and a8xx_gpu.c; the keep-alive vote in the interrupt is upstream's (onepluspad-2pro-macos, A830Irq.cpp, MIT).
//
// Linux has the lists for this chip and does not switch it on; why is not said. So it is switched on by hand only, and tried first (GpuTrial.h, offLook).
//
// THE DANGER. Who reads or writes a register of GX while it is off may stop the whole machine, and nothing here can help then. So every access goes through this gate, at the one place where registers are
// touched (GpuDriver.h, rd and wr). It lets one through only with a vote that the GMU has confirmed, and otherwise does not touch the hardware: a read gives ~0, and both are counted. One that was
// refused is a mistake in this driver, and ends the whole thing for this start.
//   A thread votes with the GMU's OOB request and waits until GX is on (GpuTrial.h, offHold).
//   The interrupt's handler cannot wait. It holds what is on with KEEPALIVE, and goes on only if the GMU's fence is open and GX is on (offAlive).
//   Three kinds of access need none. The write pointer and the registers for changing rings are behind the GMU's fence: a write that finds GX off is dropped, wakes it, and is given again
//   (NativeAdrenoRing::writeFenced). While rings are being changed the core has a keep-alive of its own, which is seen here. And what is not of GX is always on.
//
// debug.surface_gpu_off: 0, as ever; 100 to 20000, GX may go off after so many microseconds; 1, the rehearsal: everybody votes and the gate counts, but the GMU is told nothing, and GX stays on. An access
// that has no vote goes through then, and is only counted. Nothing can happen in it that does not happen without it.
// 2, another way to the same end, which all of Linux's drivers for these GPUs have: the whole GPU is taken down and started anew (slumber). Linux does it 66 ms after the last job. Here coming back takes some
// 30 to 40 ms (inferred: 28 ms of them are the GMU's answer to its first vote, measured at a start), so it is for a dark display alone, when there has been no job for two seconds (GpuTrial.h, napLook).
#pragma once
#include <stdint.h>
#ifdef KERNEL
#include <libkern/libkern.h>
#else
#include <stdio.h>
#endif

namespace m7 {
struct OffGate {
    enum : uint32_t {Open,Guarded,Rehearsed};
    uint32_t on=Open, votes=0, moves=0;     // GUARDED: GX may be off at any moment; who holds it, confirmed; the core holds it while it changes rings
    uint32_t refused=0, refusedAt=0;        // accesses without a vote, and the last of them, with bit 31 for a write
    enum : uint32_t {WritePointer=0x807, SwitchFirst=0x8c0, SwitchLast=0x8c0+0x32-1, SwitchKeep=0x1f7e5};
    // In words, as everywhere here. GBIF's are of the part around it; from 0x14000 on come the power sequencer, the GMU and its memory.
    static constexpr bool graphics(unsigned reg) {return reg<0x14000 && !(reg>=0x3c00 && reg<=0x3c46);}
    static constexpr bool fenced(unsigned reg) {return reg==WritePointer || (reg>=SwitchFirst && reg<=SwitchLast);}
    static uint32_t read(const uint32_t &v) {return __atomic_load_n(&v,__ATOMIC_SEQ_CST);}
    static void store(uint32_t &v,uint32_t to) {__atomic_store_n(&v,to,__ATOMIC_SEQ_CST);}
    bool may(unsigned reg,bool write) {
        const uint32_t how=read(on);
        if (!how || !graphics(reg) || read(votes)) return true;
        if (write ? fenced(reg):reg==SwitchFirst && read(moves)) return true;
        __atomic_add_fetch(&refused,1u,__ATOMIC_RELAXED);
        store(refusedAt,reg|(write ? 1u<<31:0));
        return how==Rehearsed;
    }
    void wrote(unsigned reg,unsigned value) {if (reg==SwitchKeep) store(moves,value&1);}
    void vote(bool up) {if (up) __atomic_add_fetch(&votes,1u,__ATOMIC_SEQ_CST);else __atomic_sub_fetch(&votes,1u,__ATOMIC_SEQ_CST);}
};
// What has come of it, for the journal and debug.surface_gpu_offstate.
struct OffState {
    enum State : unsigned {Not,Trying,On,Ended,Rehearsal};  // TRYING until GX has been off and everything was there again; ENDED: not again in this start
    // NONOTE: no word on the disk, no trial; DIED: the last time that it was on, this machine ended without a word; REFUSED, NOANSWER: the GMU's firmware; DIFFERS: registers were not as before; HUNG: the GPU
    // had to be started anew; NOVOTE: somebody came to a register without one.
    enum Why : unsigned {None,NoNote,Died,Refused,NoAnswer,Differs,Hung,NoVote};
    static constexpr unsigned rehearse=1, slumber=2, least=100, most=20000;
    static constexpr bool allowed(int us) {return !us || us==int(rehearse) || us==int(slumber) || (us>=int(least) && us<=int(most));}
    unsigned state=Not, why=None;
    unsigned us=0;                                  // what is in force, as in the switch
    unsigned looks=0, entries=0;                    // how often the service's thread looked; how often GX was off and had been on at the look before
    uint64_t seen=0, dark=0;                        // microseconds between looks, and of those with GX off at both ends
    unsigned holds=0, held=0, longest=0;            // votes of threads; of those that found it off; microseconds until it was on, at the most
    unsigned closed=0;                              // the interrupt's handler found GX off, or going
    unsigned unlike=0, unlikeAt=0, was=0, is=0;     // registers that were another after the first time, and the first of them, with its pipe above bit 16
    unsigned compared=0, tries=0;                   // ENTRIES at the last comparison; comparisons that found a difference
    unsigned naps=0, napMs=0, napDown=0, napUp=0;   // the whole GPU: how often, how long in all, and microseconds for the way down and the way up, each at the most
    unsigned napWhy=0;                              // what went wrong: DrainState's reason, bit 8 once GX had been let go, from bit 12 on the recovery's last step, from bit 16 on that of the GMU's start
    bool wasDark=false;
    unsigned at=0;
    void look(bool dark_,unsigned now) {
        if (looks++) {seen+=now-at;if (dark_ && wasDark) dark+=now-at;}
        entries+=dark_ && !wasDark;
        wasDark=dark_;at=now;
    }
};
// The same for everybody else: a copy from the service's last look, for the driver's own may go.
struct OffNote {
    static constexpr size_t room=520;
    static inline OffState last;
    static inline uint32_t refused, refusedAt, wakes, wakeSum, wakeMost;
    template<class W> static void say(const OffState &s,const OffGate &g,const W &w) {
        last=s;
        refused=OffGate::read(g.refused);refusedAt=OffGate::read(g.refusedAt);
        wakes=w.count;wakeSum=w.sum;wakeMost=w.most;
    }
    static int print(char (&text)[room]) {
        const OffState &s=last;
        return snprintf(text,room,"v=1 state=%u why=%u us=%u looks=%u entries=%u seenms=%u offms=%u holds=%u held=%u longest=%u closed=%u refused=%u refusedat=%x unlike=%u unlikeat=%x was=%x is=%x wakes=%u wakeus=%u "
            "wakemost=%u naps=%u napms=%u napdown=%u napup=%u napwhy=%x",s.state,s.why,s.us,s.looks,s.entries,unsigned(s.seen/1000),unsigned(s.dark/1000),s.holds,s.held,s.longest,s.closed,refused,refusedAt,s.unlike,s.unlikeAt,s.was,s.is,wakes,wakeSum,wakeMost,s.naps,s.napMs,s.napDown,s.napUp,s.napWhy);
    }
};
} // namespace m7
