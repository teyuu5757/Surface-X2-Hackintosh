// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// When the GPU's interrupt is taken, and when it is relied on (turnip/SurfaceTurnip.h, heed). No device of this machine has had one of the kind
// before (a shared line of the GIC), so it is tried with the desktop on the screen, never while the machine starts, and every step can be taken back:
//
//   5 s after WindowServer has come, and only once the switch of rings is settled (RingTrial.h), the interrupt is listened to. The GPU's work goes on
//   as before, by looking; the journal gets how late the looks were.
//   After 10 s with enough jobs it is relied on; 27.3-0.9.19: after 1 s and 5 jobs if an earlier start of this version has proven it.
//   If jobs end and nothing is heard, or something is wrong with the line, all is as before again,
//   and the note on the volume says so: "line  0-". 27.3-1.1.6: the next start tries once more, for what it was need not be there again; nothing but the
//   interrupt is lost by it. Given up a second time, "line  1-", it stays so in this version.
//
// The note is RingTrial's, with another name: a machine that ends without a word while the line is being tried does without it from then on, with no second time.
#pragma once
#include "RingTrial.h"

namespace m7 {
struct LineTrial {
    static constexpr unsigned restMs=5000, listenMs=10000, enough=200, knownMs=1000, knownEnough=5, deafMs=3000, deafJobs=100, proof=5000;
    enum Phase : unsigned {Waits,Listens,Relies,Over};
    enum Act : unsigned {Nothing,Listen,Rely,GiveUp};
    // SERVED: WindowServer has the GPU. SETTLED: no other trial is under way. WISHED: debug.surface_gpu_interrupt. RELIED: as it is now. FAULT: of the
    // line. ENDS: jobs it has told of; JOBS: that have ended.
    struct Seen {bool served,settled,wished,relied;unsigned fault,ends,jobs,now;};
    // All zeros at the beginning (RingTrial.h).
    RingTrial note{};
    unsigned phase=Waits,from=0,jobs=0,ends=0;
    bool waiting=false;

    bool begin(const char *word) {
        static constexpr char once[]="line  0-";
        bool again=word!=nullptr;
        for (unsigned i=0;again && i<8;i++) again=word[i]==once[i];
        const bool use=note.begin(again ? "line  1.":word,"line  ",proof);
        // Not given up by a start that went on: the machine ended in it, or nobody can read the note.
        if (!use && !note.ends) note.ends=1;
        return use;
    }
    Act look(const Seen &s) {
        if (phase==Listens || phase==Relies) if (s.fault) {phase=Over;return GiveUp;}
        switch (phase) {
            case Waits:
                if (!s.served || !s.settled || !s.wished) {waiting=false;return Nothing;}
                if (!waiting) {waiting=true;from=s.now;}
                if (s.now-from<restMs) return Nothing;
                enter(Listens,s);
                return Listen;
            case Listens:
                // 27.3-1.1.6: signed. A count that was one less than before for a moment was taken for four billion jobs that nobody had been told of, and the line given up for good
                // (27.3-1.1.5, its first start: six jobs in that minute).
                if (s.ends==ends && int(s.jobs-jobs)>=int(deafJobs) && s.now-from>=deafMs) {phase=Over;return GiveUp;}
                if (!s.wished || s.now-from<(note.state=='+' ? knownMs:listenMs) || s.ends-ends<(note.state=='+' ? knownEnough:enough)) return Nothing;
                enter(Relies,s);
                return Rely;
            case Relies:
                // By hand, to compare the two: it is listened to all the time.
                return s.wished==s.relied ? Nothing:s.wished ? Rely:Listen;
        }
        return Nothing;
    }
    // The line did what it should for long enough.
    bool proven(const Seen &s) {return phase==Relies && note.used(s.now-from,s.ends-ends);}

private:
    void enter(unsigned to,const Seen &s) {phase=to;from=s.now;jobs=s.jobs;ends=s.ends;}
};
} // namespace m7
