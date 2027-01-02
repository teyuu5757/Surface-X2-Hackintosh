// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/wifi/RadioRest.h on a clock that only the test moves, looked at every 250 ms as the Wi-Fi driver's thread does when nothing comes.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include "../../drivers/wifi/RadioRest.h"
using surface6::RadioRest;
struct Plant {
    RadioRest r;
    bool on = true, dark = false, also = false;         // ALSO: beside a lit display, too
    unsigned litAt = 0, packets = 0, now = 5000, changes = 0, rested = 0;
    double part = 0;
    // MS milliseconds with RATE packets a second, looked at every STEP.
    bool run(unsigned ms, double rate = 2, unsigned step = 250)
    {
        for (unsigned end = now + ms; int(end - now) > 0;) {
            now += step;
            part += rate * step / 1000;
            packets += unsigned(part);
            part -= unsigned(part);
            const bool was = r.rests, is = r.look(on, dark, litAt, packets, now, also);
            changes += was != is;
            rested += is ? step : 0;
        }
        return r.rests;
    }
    void light() { litAt = now ? now : 1; }
};
int main()
{
    // Dark: after ten seconds. On again: with the very next look, even while the display still counts as dark, and the next ten seconds as well.
    {
        Plant a;
        assert(!a.run(60000) && !a.r.times);
        a.dark = true;
        assert(!a.run(9750) && a.run(1250) && a.r.times == 1);
        a.light();
        assert(!a.run(250) && a.r.lights == 1 && !a.run(5000));
        a.dark = false;
        assert(!a.run(60000));
        a.dark = true;
        assert(a.run(11250) && a.r.times == 2);
        a.dark = false;                     // whoever forgets to say that it comes on
        assert(!a.run(250) && a.r.lights == 2);
    }
    // Beside a lit display: after three seconds without much, awake with the next second that has more, and again three seconds after the light has come on.
    {
        Plant a;
        a.also = true;
        assert(!a.run(3000) && a.run(1250) && a.r.times == 1);
        assert(!a.run(1250, 300) && !a.run(60000, 300) && !a.run(2000) && a.run(2500) && a.r.traffics == 1);
        a.dark = true;
        assert(a.run(60000) && a.changes == 3);
        a.light();
        a.dark = false;
        assert(!a.run(250) && a.r.lights == 1 && !a.run(2500) && a.run(2000));
        a.on = false;
        assert(!a.run(250) && !a.run(60000));
    }
    // A connection has to stand for half a minute, and each new one again; also when the milliseconds go round.
    for (unsigned from : {5000u, ~0u - 10000, 0u}) {
        RadioRest r;
        assert(!r.stands(false, from) && !r.stands(true, from) && !r.stands(true, from + 29000) && r.stands(true, from + 30001) && r.stands(true, from + 600000) && r.stands(true, from + 3000000000u));
        assert(!r.stands(false, from + 600250) && !r.stands(true, from + 600500) && !r.stands(true, from + 629000) && r.stands(true, from + 630600));
    }
    // A download, a file over ssh, somebody who types: awake within a second and a quarter, for as long as it goes on and ten seconds more.
    for (const double rate : {2700., 300., 21.}) {
        Plant a;
        a.dark = true;
        assert(a.run(60000));
        assert(!a.run(1250, rate) && a.r.traffics == 1 && a.r.most >= 20);
        assert(!a.run(120000, rate) && a.changes == 2);
        assert(!a.run(9000) && a.run(2500) && a.r.times == 2);
    }
    // What a network says by itself does not wake it, nor does one burst that is less than that in a second.
    {
        Plant a;
        a.dark = true;
        assert(a.run(600000, 12) && a.changes == 1 && a.r.most < 20);
        a.packets += 7;
        assert(a.run(60000, 12) && a.changes == 1);
    }
    // Looked at seldom: 24 packets in two seconds are 12 a second.
    {
        Plant a;
        a.dark = true;
        assert(a.run(60000, 12, 2000) && a.changes == 1 && !a.run(2000, 24, 2000));
    }
    // A burst every 15 s: it does not go to and fro more than that.
    {
        Plant a;
        a.dark = true;
        for (unsigned i = 0; i < 20; ++i) { a.run(14000); a.run(1000, 200); }
        assert(a.changes <= 40 && a.rested > 60000);
    }
    // Looked at for each packet while much comes: a look after 2 ms says nothing of a second.
    {
        Plant a;
        a.dark = true;
        assert(a.run(20000));
        const unsigned at = a.r.at;
        assert(a.r.look(true, true, 0, a.packets + 3, at + 2) && a.r.look(true, true, 0, a.packets + 300, at + 999) && !a.r.look(true, true, 0, a.packets + 300, at + 1000));
    }
    // Switched off while it rests; and the clock and the packets go round.
    {
        Plant a;
        a.dark = true;
        a.now = ~0u - 15000;
        a.packets = ~0u - 20;
        assert(a.run(12000) && a.run(30000) && a.changes == 1);
        a.on = false;
        assert(!a.run(250) && !a.r.lights && !a.run(60000));
    }
    puts("PASS the radio rests while the display is dark and nothing much is sent");
}
