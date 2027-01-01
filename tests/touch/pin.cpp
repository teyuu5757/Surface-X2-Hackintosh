// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The panel's pin as an interrupt (TouchPin.h, LineWake.h), with a panel that holds the pin low as long as a report waits, and the pin's registers as
// pinctrl-msm.c describes them: what a level has raised stays noted until it is cleared, and is noted again if it is still there.
#include "../../drivers/touch/TouchPin.h"
#include "../../drivers/touch/TouchPace.h"
#include "../../platform/LineWake.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace surface6;

struct World;
struct Io { World *w = nullptr; void arm(unsigned ms); void cancel(); bool block(); void wake(); void let(bool on); };
struct World {
    LineWake<Io> wake;
    TouchPin pin;
    TouchPace looks;
    unsigned config = 0xab0000c0, noted = 0;                            // as the firmware left it, with bits that are nobody's business
    bool dead = false, low = false, stubborn = false, listed = false;   // no interrupt; the pin; it stays low; the line of the GIC
    uint64_t us = 1000000, due = 0, since = 0, worst = 0, first = 0, sum = 0;
    bool armed = false, woken = false, fresh = false;
    std::vector<uint64_t> comes;                                        // when the panel has a report, the last one first
    unsigned waiting = 0, reports = 0, reads = 0, sleeps = 0;
    World() { wake.io.w = this; }
    unsigned get(unsigned r) { if (r == TouchPin::config) return config; assert(r == TouchPin::level); return !low; }
    void set(unsigned r, unsigned v)
    {
        if (r == TouchPin::config) config = v;
        else { assert(r == TouchPin::status && !v); noted = 0; }
        raise();
    }
    void raise()
    {
        if (low && (config & 0xff) == 0x71) noted = 1;
        if (noted && listed && !dead) { wake.ring(); assert(!listed); }
    }
    void pass(uint64_t to)
    {
        while (!woken) {
            if (comes.empty() || comes.back() > to) { us = us < to ? to : us; return; }
            us = us < comes.back() ? comes.back() : us;
            comes.pop_back();
            if (!waiting++) since = us;
            low = true;
            raise();
        }
    }
    void step()                                                         // i2c_hid_step: reads what waits, 1.5 ms each
    {
        for (unsigned i = 0; i < 2 && low; ++i) {
            ++reads;
            const bool there = waiting;
            if (there) { const uint64_t late = us - since; worst = late > worst ? late : worst; sum += late; if (fresh) { first = late > first ? late : first; fresh = false; } --waiting; ++reports; since = us; }
            const uint64_t to = us + 1500;
            woken = false; pass(to); us = us < to ? to : us;
            if (!waiting) low = stubborn;
            if (!there) break;
        }
    }
    void run(uint64_t until)
    {
        while (us < until) {
            const unsigned had = reports;
            step();
            const unsigned pause = looks.next(us, reports);
            wake.rest(us / 1000, (pause + 999) / 1000, false, pin.stuck(*this, reports != had), [&] { return pin.waits(*this); });
            us += 5;
        }
    }
};
void Io::arm(unsigned ms) { assert(!w->armed && ms); w->armed = true; w->woken = false; w->due = w->us + ms * 1000ull; }
void Io::cancel() { assert(w->armed); w->armed = false; }
bool Io::block() { assert(w->armed); ++w->sleeps; w->pass(w->due); w->armed = false; return !w->woken; }
void Io::wake() { if (w->armed) w->woken = true; }
void Io::let(bool on) { w->listed = on; if (on) w->raise(); }

// TOUCHES of half a second with a report every 8.3 ms, one every three seconds.
static void touches(World &w, unsigned n)
{
    for (unsigned t = 0; t < n; ++t) {
        w.fresh = true;
        std::vector<uint64_t> at;
        const uint64_t from = w.us + 1000 + unsigned(rand()) % 20000;
        for (unsigned i = 0; i < 60; ++i) at.insert(at.begin(), from + i * 8333);
        w.comes = at;
        w.run(w.us + 3000000);
        assert(w.comes.empty() && !w.waiting);
    }
}
int main()
{
    srand(5);
    World w;
    assert(w.pin.begin(w) && w.config == 0xab000071 && !w.pin.begin(w));
    w.wake.begin(w.us / 1000);
    touches(w, 3);
    assert(w.wake.trust.relies() && w.reports == 180);
    w.worst = w.first = w.sum = 0; w.reports = 0;
    touches(w, 40);
    const unsigned mean = unsigned(w.sum / w.reports);
    assert(w.reports == 2400 && w.worst < 50 && !w.wake.trust.missed && !w.wake.empty);
    w.sleeps = 0;
    w.run(w.us + 60000000);
    assert(w.sleeps <= 245);                                            // nobody there: four looks a second
    const unsigned worst = unsigned(w.worst);

    World d;                                                            // the interrupt never comes: as before
    d.dead = true;
    assert(d.pin.begin(d));
    d.wake.begin(d.us / 1000);
    touches(d, 40);
    assert(d.reports == 2400 && d.worst <= 16100 && !d.wake.trust.relies());
    printf("a report waits %u us, at most %u; without the interrupt %u, at most %u\n", mean, worst, unsigned(d.sum / d.reports), unsigned(d.worst));

    World s;                                                            // the pin stays low, and nothing is there
    assert(s.pin.begin(s));
    s.wake.begin(s.us / 1000);
    touches(s, 3);
    s.stubborn = s.low = true; s.reads = 0;
    s.run(s.us + 60000000);
    assert(s.reads < 8000);                                             // a read a pause, as before, and not all the time
    s.stubborn = false; s.low = false;
    touches(s, 3);
    assert(s.reports == 360);

    w.pin.end(w);
    assert(w.config == 0xab0000c0 && !w.pin.on);
    puts("PASS the panel's pin: every report at once, nothing for a finger that is not there, a dead line and a pin that lies");
}
