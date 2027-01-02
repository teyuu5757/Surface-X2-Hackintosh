// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.8. The touch panel's controller rests while the display is dark. debug.surface_touch_rest: 0 never, 1 always, 2, as after every start, once it is known that no tap is lost
// by it on this machine (TouchTrust).
//
// Until now it was told once, at the start, that it is on, and then looked for fingers day and night. The protocol has a word for the other state, SET_POWER with SLEEP: Microsoft's "HID over
// I2C Protocol Specification" 1.0, 7.2.8 and 8. By it the controller takes as little as it can, goes back to ON at once when it is told so, and needs no reset for that. Its supply
// stays on. Linux sends the same word when the system sleeps and when it ends.
//
// A finger on the dark display lights it (drivers/buttons/Buttons.h). In SLEEP a controller MAY ask to be woken by its line; whether this one does is not known. If it does it is woken, and
// what it has to say then counts as ever. If it does not, a finger lights nothing while this is on.
//
// The way back, one step after the other until one helps:
//   it is asked whether it is there, by a read, for a word that nobody takes may stay in the serial engine and block it (geni-i2c.c, fail()); then ON, and its description has to come back
//   as it was at the start. Linux says nothing for 60 ms after ON (i2c-hid-core.c), and the specification allows a second for it: so long is this tried
//   the start anew, with the protocol's own reset, twice
//   the same behind a pulse on its reset line, again and again, ever more rarely; touch is not given up because of a rest
// From the second step on there is no more rest in this start. The same is done if the bus or the controller fails at any time after a rest, where touch used to end. What nobody can see from here is a controller that answers and finds no finger: switching back to 0 starts one that has rested
// anew as well.
//
// IO, all from the panel's own thread: idle(), it runs, no finger is there and nothing waits; line(), it asks for something; rang(), it has since this was asked last; there(), it answers to its address; power(on), 0 once it has taken the word; answers(), its description
// is the one of the start; again(pulse), the start anew is begun; runs() and dead(), what has become of it; reports(), lifts(), how many whole looks at the fingers and how many fingers less so far; tap(), a finger was there; ms(), pause(ms).
#pragma once
#include <stdint.h>

namespace surface6 {
// 27.3-1.1.10. Nothing but a finger can show whether a controller in SLEEP asks for its host. So that is kept from one start to the next, in /private/var/log/surface-touchrest.txt: RINGS, three
// times a finger on the dark display was heard of out of the rest, which takes somebody who has set the switch to 1 and taps; FAILS, a rest went wrong since. Without either it does not rest.
struct TouchTrust {
    enum : unsigned { Unknown, Rings, Fails };
    static constexpr const char *file = "surface-touchrest.txt", *words[] = {"unknown", "rings", "fails"};
    static constexpr unsigned enough = 3;
    static unsigned of(const char *word)
    {
        for (unsigned k = Rings; k <= Fails; ++k) {
            unsigned i = 0;
            while (words[k][i] && words[k][i] == word[i]) ++i;
            if (!words[k][i] && (!word[i] || word[i] == ' ')) return k;
        }
        return Unknown;
    }
    static constexpr bool wants(unsigned set, unsigned known) { return set == 1 || (set == 2 && known == Rings); }
    static constexpr unsigned learns(unsigned known, unsigned fingers, bool failed) { return failed ? unsigned(Fails) : fingers >= enough ? unsigned(Rings) : known; }
};
template<class IO> struct TouchRest {
    enum State : unsigned { Awake, Rests, Repairs };
    // REFUSED: it did not take the word for SLEEP. SILENT: it did not come back by the word alone. RESTLESS: it asks again and again and has nothing.
    enum Why : unsigned { Fine, Refused, Silent, Restless };
    static constexpr unsigned before = 2000, look = 50, asks = 3, tries = 5, settle = 60, longer = 80, patience = 3000, pace = 200, slow = 10000, hears = 300, drains = 2000, most = 5;     // milliseconds, and how often
    IO &io;
    unsigned state = Awake, why = 0, times = 0, alerts = 0, taps = 0, slowest = 0, took = 0, repairs = 0, seconds = 0;
    unsigned fingers = 0;           // it asked out of its rest, and a finger was there
    bool failed = false;
    explicit TouchRest(IO &i) : io(i) {}

    // Before each look at the panel. Not 0: it rests; nothing else is done for so many milliseconds.
    unsigned turn(bool wanted, bool dark)
    {
        const unsigned now = io.ms();
        if (state == Repairs) {
            if (io.runs()) { state = Awake; since = now; }
            else if (now - since >= (io.dead() ? rung < 3 ? pace : slow : rung < 3 ? patience : slow)) repair();
            return 0;
        }
        if (state == Awake && times && io.dead()) { failed = true; why = Silent; rung = 0; repair(); return 0; }
        if (state == Rests) {
            const bool asked = io.rang();
            if (wanted && dark && !asked) return look;
            if (asked) { ++alerts; alerted = true; had = io.reports(); lifted = io.lifts(); }
            seconds += (now - since) / 1000;
            wake();
            says = io.line();
            alertAt = io.ms();
            return 0;
        }
        if (alerted && now - alertAt >= (io.line() ? drains : hears)) {        // not while it still has something to say
            alerted = false;
            // A finger that was gone before it was awake again: what it said of it was the end alone.
            if (io.reports() == had) { if (++barren >= most) { failed = true; why = Restless; } }
            else { barren = 0; fingers += says; if (io.lifts() == lifted && io.idle()) { ++taps; io.tap(); } }
        }
        if (!wanted && times && !fresh) { fresh = true; rung = 0; repair(); return 0; }        // switched off: as after the start
        if (!wanted || !dark || failed || alerted || !io.idle()) { since = now; return 0; }
        if (now - since < before) return 0;
        ++times;
        fresh = false;
        if (io.power(false)) {
            // Whether it has heard it is not known.
            if (++refused >= asks) { failed = true; why = Refused; }
            wake();
            return 0;
        }
        refused = 0;
        (void)io.rang();                // what was before does not count
        state = Rests;
        since = now;
        return look;
    }
private:
    unsigned since = 0, alertAt = 0, had = 0, lifted = 0, barren = 0, refused = 0, rung = 0;
    bool alerted = false, fresh = true;
    bool says = false;              // it had something to say as soon as it was awake: a finger that came later proves nothing

    void wake()
    {
        const unsigned from = io.ms();
        for (unsigned i = 0; i < tries; ++i) {
            if (i) io.pause(i * longer);
            if (!io.there() || io.power(true)) continue;
            io.pause(settle);
            if (!io.answers()) continue;
            state = Awake;
            since = io.ms();
            took = since - from;
            if (took > slowest) slowest = took;
            return;
        }
        failed = true;
        why = Silent;
        rung = 0;
        repair();
    }
    void repair()
    {
        state = Repairs;
        ++repairs;
        io.again(rung >= 2);
        if (rung < 3) ++rung;
        since = io.ms();
    }
};
} // namespace surface6
