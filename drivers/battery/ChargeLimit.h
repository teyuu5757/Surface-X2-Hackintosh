// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.12. The charge limit that somebody sets in macOS, and the SAM that keeps it, for it is the SAM that charges the battery here.
//
// The SAM's two commands, in its category for the battery (2), were found in Windows' drivers by the people of linux-surface and written down in public (linux-surface/kernel,
// pull request 167; facts only, no code is from there):
//   0x09  how it charges: the ways that it knows, a bit each, the way now, the one before, and the limit in percent. Ten bytes
//   0x0a  how it is to charge: the way and four bytes with it, of which the first is the limit. One byte comes back, 0 for yes
// The ways: 0 as it thinks best, which is how it leaves the factory; 1 up to a limit; 2 without a limit for some time. It takes 50 to 80 percent and nothing else.
//   [measured by others on a Surface Laptop 8 with this chip and on a Surface Pro 11] above the limit the SAM empties the battery down to it, with the charger plugged in, by about
//   6 W; it holds it there, and charges again from 3 to 5 percent below
//   [not known] whether the SAM keeps the limit when the machine is switched off. Probably; then it counts in Windows, too. To take it back: way 0, which is what is
//   sent when the limit is switched off in macOS
//
// The order, which is the rule here: the first answer of this machine is in the journal and on the disk before anything is ever sent (KEPT); what has been sent is read again, and only if it is
// there now macOS hears that its limit holds; if it is not, what was there before is sent back, and nothing more in this start (OFF). An answer that does not look as written above: nothing
// is sent at all. It is only ever told to charge less. Nothing is said about currents, voltages or temperatures.
#pragma once
#include <stdint.h>

namespace charge {
// What macOS wants, in one word, for two threads: nobody has said anything yet, or so many percent, where 0 and 100 are no limit.
struct Wish {
    bool any = false;
    unsigned percent = 0, flags = 0;
    static constexpr unsigned pack(unsigned percent, unsigned flags) { return 1u << 31 | (flags & 255) << 8 | (percent & 255); }
    static constexpr Wish of(unsigned w) { return {bool(w >> 31), w & 255, w >> 8 & 255}; }
};
struct Limit {
    enum State : unsigned { Unasked, Known, Without };          // WITHOUT: the SAM does not answer, or not like this, or has no such way
    enum Way : unsigned { Own, User, None };
    enum : unsigned { Strange = 100 };                          // ERROR: an answer of another form
    static constexpr unsigned least = 50, most = 80, below = 5, every = 300000;       // EVERY: milliseconds between two looks at what has not been changed by us
    static constexpr unsigned silences = 5, looks = 8, between = 50;    // so often it may be silent at first; so often it is asked whether it has done it, so many milliseconds apart
    unsigned state = Unasked, error = 0, status = 0, ways = 0, way = 0, before = 0, percent = 0;
    unsigned missed = 0, sent = 0, at = 0, size = 0;
    uint8_t raw[16]{};                                          // the last answer as it came
    bool off = false;

    static constexpr bool takes(unsigned percent) { return !percent || percent == 100 || (percent >= least && percent <= most); }
    static constexpr unsigned aim(Wish w) { return w.percent == 100 ? 0 : w.percent; }
    unsigned now() const { return state == Known && way == User ? percent : 0; }         // the limit that holds, 0: none
    bool agrees(Wish w) const { return state == Known && takes(w.percent) && aim(w) == now(); }
    // Neither yes nor no: the SAM has not said anything yet, or may be told as soon as its first answer is on the disk.
    bool undecided(Wish w, bool may, bool kept) const { return state == Unasked || (state == Known && may && !kept && !off && w.any && takes(w.percent) && !agrees(w)); }
    // On the charger, near the limit or above it, and not charged: that is why.
    bool holds(bool external, bool charging, unsigned pct) const { return external && !charging && now() && pct + below >= now(); }

    // IO: ask(bytes, room, got) and set(percent, status), 0 or an error; pause(ms). By the thread that talks to the SAM, each round. MAY: something may be sent, and KEPT. True: there is news.
    template<class IO> bool step(IO &io, Wish wish, bool may, bool kept, unsigned ms)
    {
        if (state == Without) return false;
        bool news = false;
        if (state == Unasked || ms - at >= every) news = look(io, ms);
        if (state != Known || off || !may || !kept || !wish.any || !takes(wish.percent) || agrees(wish)) return news;
        // What holds now may be a limit from Windows, or of a start before.
        const unsigned old = now();
        if (old && !takes(old)) return news;
        ++sent;
        const unsigned why = io.set(aim(wish), status);
        if (!comes(io, ms, aim(wish))) {
            const unsigned said = status;
            off = true;
            (void)io.set(old, status);
            (void)comes(io, ms, old);
            status = said;
        }
        if (why) error = why;                                   // also if it was done: then the answer alone is missing
        return true;
    }
private:
    // After something has been sent, until the SAM says that it is so. Whether it says so at once is not known, and powerd does not ask a second time.
    template<class IO> bool comes(IO &io, unsigned ms, unsigned to)
    {
        for (unsigned i = 0; i < looks; ++i) {
            if (i) io.pause(between);
            (void)look(io, ms);
            if (!error && now() == to) return true;
        }
        return false;
    }
    static bool known(const uint8_t (&b)[16], unsigned n)
    {
        if (n < 10 || !(b[0] & 1) || b[0] > 7 || b[1] || b[2] || b[3] || b[4] > None || b[5] > None) return false;
        return b[4] == None || (!b[7] && !b[8] && !b[9] && (b[4] == User ? b[6] >= least && b[6] <= 100 : true));
    }
    template<class IO> bool look(IO &io, unsigned ms)
    {
        uint8_t b[16]{};
        unsigned got = 0;
        const unsigned was = state, wasWay = way, wasPercent = percent;
        at = ms;
        error = io.ask(b, sizeof(b), got);
        if (got) { size = got; for (unsigned i = 0; i < sizeof(raw); ++i) raw[i] = b[i]; }
        if (!error && !known(b, got)) error = Strange;
        if (error) {
            // At first it may be silent for some time, or answer once in another way. Later what is known stays so.
            if (state == Unasked && ++missed < (error == Strange ? 2 : silences)) return false;
            if (state == Unasked) state = Without;
            return state != was;
        }
        ways = b[0];
        way = b[4];
        before = b[5];
        percent = b[6];
        state = b[0] & 1u << User ? Known : Without;
        return state != was || way != wasWay || percent != wasPercent;
    }
};
} // namespace charge
