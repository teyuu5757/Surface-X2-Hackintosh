// SPDX-License-Identifier: MIT
// 27.3-0.0.3. Which rows of the frequency table the GPU may use on this machine,
// found out one after the other and kept from start to start.
//
// 572 MHz has run for weeks. rc22 hung at 915 MHz, without the settings of the
// adaptive clock (GpuProtocol.h) and before rc24 repaired the change of contexts;
// which of the two it was is not known. So a row above is tried only when the one
// below has worked for a minute, the note says so before the first vote for it,
// and a start that finds a row still being tried stays below that row for good.
// A normal shutdown takes the mark back: the desktop's client leaves before the
// volume does.
//
// The note, eight characters: "a+p4t5c6" - the adaptive clock ('?' being tried,
// '+' works, '-' does not, '.' not decided), the highest row proven, the row
// being tried (0: none) and the highest allowed.
#pragma once

namespace m7 {
struct Ladder {
    static constexpr unsigned base=3, rows=9;       // Governor::safe and Governor::rows
    // The time in use before the next row: a row that nothing is known of, and one that has been proven.
    static constexpr unsigned direct=7;             // 1070 MHz
    static constexpr unsigned prove=60000, warm=10000, work=300;
    char adaptive='.';
    unsigned proven=base, trying=0, ceiling=rows, usedMs=0, done=0;

    static bool digit(char c,unsigned low,unsigned high) {return c>=char('0'+low) && c<=char('0'+high);}
    bool parse(const char *w) {
        if (w[0]!='a' || (w[1]!='?' && w[1]!='+' && w[1]!='-' && w[1]!='.') || w[2]!='p' || !digit(w[3],base,rows) ||
            w[4]!='t' || !(w[5]=='0' || digit(w[5],base+1,rows)) || w[6]!='c' || !digit(w[7],base,rows)) return false;
        adaptive=w[1]; proven=unsigned(w[3]-'0'); trying=unsigned(w[5]-'0'); ceiling=unsigned(w[7]-'0');
        return proven<=ceiling && (!trying || (trying==proven+1 && trying<=ceiling && adaptive=='+'));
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
    // At a start, with the note of the last one, or null when there is none.
    // True: the adaptive clock is to be used. The note is then written first.
    bool begin(const char *note) {
        *this={};
        if (note && !parse(note)) plain();
        if (adaptive=='?') plain();                 // the last start did not get through
        if (trying) lock(trying);
        if (adaptive=='.') adaptive='?';
        return adaptive!='-';
    }
    // The first start of a version, with the note that the version before it has
    // left. Its rows were OLDER; one that it has proven, with a clock that works,
    // is not proven again, and what it has locked stays locked.
    bool inherit(const char *note,unsigned older) {
        Ladder last;
        if (!last.parse(note) || last.adaptive!='+') return false;
        if (last.trying) last.lock(last.trying);
        *this={};
        proven=last.proven;
        if (last.ceiling<older) ceiling=last.ceiling;
        adaptive='?';
        // 27.3-0.0.5, the user's decision: with 1070 MHz proven and nothing locked,
        // the highest row at once. It counts as being tried, so that a machine
        // that freezes there stays one below it from the next start on.
        if (proven>=direct && ceiling==rows) {
            adaptive='+';
            if (proven<rows) {proven=rows-1;trying=rows;}
        }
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
    // The GPU worked at LEVEL for the MS that went by, and COUNT submissions
    // have ended there. True: the note has something new to say, and OPENED() is called
    // once it is on the disk.
    bool used(unsigned level,unsigned ms,unsigned count) {
        if (adaptive=='-' || level!=most()) return false;
        if (usedMs<prove) usedMs+=ms;
        done+=count;
        const bool known=!trying && adaptive=='+';
        if (known && proven==ceiling) return false;
        return usedMs>=(known ? warm:prove) && done>=work;
    }
    // What the note says after that.
    Ladder next() const {
        Ladder n=*this;
        n.usedMs=n.done=0;
        n.adaptive='+';
        if (trying) {n.proven=trying;n.trying=0;}
        if (n.proven<n.ceiling) n.trying=n.proven+1;
        return n;
    }
    // The desktop has left, and nothing went wrong: the next start tries again. True: the note changes.
    bool rest() {
        if (!trying && adaptive!='?') return false;
        trying=0;
        if (adaptive=='?') adaptive='.';
        usedMs=done=0;
        return true;
    }
};
} // namespace m7
