// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.0.3. Which rows of the frequency table the GPU may use on this machine,
// found out in use and kept from start to start.
//
// 572 MHz has run for weeks. rc22 hung at 915 MHz, without the settings of the
// adaptive clock (GpuProtocol.h). Up to 27.3-0.0.22 a row counted as proven after
// a minute in which the GPU was at it, whatever it had to do. 1350 MHz was proven
// that way by a desktop that kept the GPU a third busy, and half a minute later
// the machine reset when a program gave it work without a pause.
//
// 27.3-0.0.23: a row is proven by the GPU's work, some of it without a pause. The
// highest row is used first, with a mark in the note before the first vote for
// it; a start that finds the mark goes one row down. So a machine that does not
// bear a row finds the one it does. A normal shutdown takes the mark back: the
// desktop's client leaves before the volume does.
//
// The note, eight characters: "a+p3t9c9" - the adaptive clock ('?' being tried,
// '+' works, '-' does not, '.' not decided), the highest row proven, the row
// being tried (0: none) and the highest allowed.
#pragma once

namespace m7 {
struct Ladder {
    static constexpr unsigned base=3, rows=9;       // Governor::safe and Governor::rows
    // What proves a row: the GPU's work there in ms, of that in windows without a pause, and submissions.
    static constexpr unsigned prove=20000, full=800, work=300;
    char adaptive='.';
    unsigned proven=base, trying=0, ceiling=rows, busyMs=0, fullMs=0, done=0;

    static bool digit(char c,unsigned low,unsigned high) {return c>=char('0'+low) && c<=char('0'+high);}
    bool parse(const char *w) {
        if (w[0]!='a' || (w[1]!='?' && w[1]!='+' && w[1]!='-' && w[1]!='.') || w[2]!='p' || !digit(w[3],base,rows) ||
            w[4]!='t' || !(w[5]=='0' || digit(w[5],base+1,rows)) || w[6]!='c' || !digit(w[7],base,rows)) return false;
        adaptive=w[1]; proven=unsigned(w[3]-'0'); trying=unsigned(w[5]-'0'); ceiling=unsigned(w[7]-'0');
        return proven<=ceiling && (!trying || (trying>proven && trying<=ceiling && adaptive=='+'));
    }
    void print(char (&w)[9]) const {
        const char text[9]={'a',adaptive,'p',char('0'+proven),'t',char('0'+trying),'c',char('0'+ceiling),0};
        for (unsigned i=0;i<9;i++) w[i]=text[i];
    }
    // Nothing above the base without the adaptive clock.
    void plain() {adaptive='-';proven=ceiling=base;trying=0;}
    // The GPU hung, or refused the vote, at this row. Up to the base only the
    // adaptive clock can be new, and the two lowest rows do not have it.
    void lock(unsigned level) {
        if (level==base && adaptive=='?') {plain();return;}
        if (level<=base) {rest();return;}
        ceiling=level-1; trying=0;
        if (proven>ceiling) proven=ceiling;
    }
    // The highest row allowed is the one to try. True: the note has to say so before it is used.
    bool open() {
        if (adaptive!='+' || trying || proven==ceiling) return false;
        trying=ceiling;
        busyMs=fullMs=done=0;
        return true;
    }
    // At a start, with the note of the last one, or null when there is none.
    // True: the adaptive clock is to be used. The note is then written first.
    bool begin(const char *note) {
        *this={};
        if (note && !parse(note)) plain();
        if (adaptive=='?') plain();                 // the last start did not get through
        if (trying) lock(trying);
        if (adaptive=='.') adaptive='?';
        open();
        return adaptive!='-';
    }
    // The first start of a version, with the note that the version before it has
    // left. LOADED: its rows were proven as here. Otherwise all it says is that
    // the adaptive clock works.
    bool inherit(const char *note,bool loaded) {
        Ladder last;
        if (!last.parse(note) || last.adaptive!='+') return false;
        if (last.trying) last.lock(last.trying);
        *this={};
        adaptive='+';
        if (loaded) {proven=last.proven;ceiling=last.ceiling;}
        open();
        return true;
    }
    unsigned most() const {return trying ? trying:proven;}
    // The firmware's table may be shorter.
    void limit(unsigned levels) {
        if (levels<base) levels=base;
        if (ceiling>levels) ceiling=levels;
        if (trying>ceiling) trying=0;
        if (proven>ceiling) proven=ceiling;
    }
    // MS went by at LEVEL, of which the GPU worked BUSY, and COUNT submissions
    // have ended. True: the note has something new to say.
    bool used(unsigned level,unsigned ms,unsigned busy,unsigned count) {
        if (adaptive=='-' || level!=most() || (adaptive=='+' && !trying)) return false;
        if (busy>ms) busy=ms;
        if (busyMs<prove) busyMs+=busy;
        if (busy*20>=ms*19 && fullMs<full) fullMs+=ms;
        done+=count;
        // At the base, where only the adaptive clock is new, a desktop's work will do.
        return busyMs>=prove && done>=work && (!trying || fullMs>=full);
    }
    // What the note says after that.
    Ladder next() const {
        Ladder n=*this;
        n.busyMs=n.fullMs=n.done=0;
        n.adaptive='+';
        if (trying) {n.proven=trying;n.trying=0;}
        n.open();
        return n;
    }
    // The desktop has left, and nothing went wrong: the next start tries again. True: the note changes.
    bool rest() {
        if (!trying && adaptive!='?') return false;
        trying=0;
        if (adaptive=='?') adaptive='.';
        busyMs=fullMs=done=0;
        return true;
    }
};
} // namespace m7
