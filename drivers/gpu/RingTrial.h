// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Whether the GPU may go from one command ring to another on this machine, kept from start to start like the rows of its clock (GpuLadder.h).
//
// Until 27.3-0.2.8 every job ran on one ring, for a switch lost registers of the 3D pipes. The cause is in the command processor's microcode:
// without the privilege of the ring's own packets (CP_APRIV_CNTL, RBPRIVLEVEL) it passes over CP_ME_INIT, and never hears of the list of
// registers to put back (turnip/microcode.c shows it). With that one bit a start is different from all before it, so the note on the volume
// says that it is being tried before the command processor starts.
//
// A GPU that does not start leaves no desktop, and then the bit is the first suspect: the next start is as before, for good. Once it has
// started, whatever ends the machine may have nothing to do with it: the second time counts.
//
// The note, eight characters: "rings 0s" - how many starts have not come to a good end, and '.' to be tried, 's' starting, 'r' running,
// '+' works, '-' does not.
#pragma once

namespace m7 {
struct RingTrial {
    // What proves it: so long with the desktop, and so many switches. How many bad ends it takes.
    static constexpr unsigned proveMs=60000, prove=200, most=2;
    // The driver's memory comes as zeros and no constructor runs: BEGIN sets all of it.
    const char *name="rings ";      // six characters; LineTrial.h has a note of its own
    unsigned times=prove;           // of what USED counts
    char state='.';
    unsigned ends=0;

    bool parse(const char *w) {
        for (unsigned i=0;i<6;i++) if (w[i]!=name[i]) return false;
        if (w[6]<'0' || w[6]>char('0'+most)) return false;
        if (w[7]!='.' && w[7]!='s' && w[7]!='r' && w[7]!='+' && w[7]!='-') return false;
        ends=unsigned(w[6]-'0');state=w[7];
        return true;
    }
    void print(char (&w)[9]) const {
        for (unsigned i=0;i<6;i++) w[i]=name[i];
        w[6]=char('0'+ends);w[7]=state;w[8]=0;
    }
    bool trying() const {return state=='s' || state=='r';}
    // At a start, with the note of the last one, or null when there is none. True: the ring gets its privilege, and the note is written first.
    bool begin(const char *note,const char (&called)[7]="rings ",unsigned needs=prove) {
        name=called;times=needs;state='.';ends=0;
        if (note && !parse(note)) state='-';
        if (state=='s') state='-';
        else if (state=='r') state=++ends<most ? 's':'-';
        else if (state=='.') state='s';
        return state!='-';
    }
    // The GPU runs, and its own checks have found nothing lost. True: the note has something new to say.
    bool started() {
        if (state!='s') return false;
        state='r';
        return true;
    }
    // It does not run, or registers are lost all the same. True as above.
    bool failed() {
        const bool news=state!='-';
        state='-';
        return news;
    }
    // MS since the GPU runs, and its SWITCHES since then. True as above.
    bool used(unsigned ms,unsigned switches) {
        if (state!='r' || ms<proveMs || switches<times) return false;
        state='+';ends=0;
        return true;
    }
    // The desktop has left, and nothing went wrong: the next start begins afresh. True as above.
    bool rest() {
        if (!trying()) return false;
        state='.';ends=0;
        return true;
    }
    // The desktop is back, on a GPU that has run all the time.
    bool resume() {
        if (state!='.') return false;
        state='r';
        return true;
    }
};
} // namespace m7
