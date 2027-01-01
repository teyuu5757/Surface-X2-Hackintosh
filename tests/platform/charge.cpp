// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/battery/Charge.h with a clock of its own: a charger that comes at any moment, a full battery, one that is nearly empty.
#include "../../drivers/battery/Charge.h"
#include <cassert>
#include <initializer_list>
#include <vector>

using namespace charge;

// The driver's loop. A question takes 1 ms and a full reading 7 (measured: a round of 3006 ms with a pause of 3000).
struct Machine {
    unsigned now = 5000, plugged = 0, unplugged = 0, charging = 0, silentUntil = 0, asked = 0, rounds = 0;
    bool was = false;
    Pace pace{};
    bool on() const { return plugged && now >= plugged && !(unplugged && now >= unplugged); }
    unsigned state() const { return on() && now >= charging ? 2 : 1; }
    // One round, and what it was worth.
    Pace::Step round()
    {
        now += 7;
        ++rounds;
        const bool is = on(), edge = is != was;
        was = is;
        return pace.look(edge, is, state(), now);
    }
    void pause()
    {
        watch(pace.pause(), was, [&](unsigned ms) { now += ms; return false; }, [&](bool &answer) {
            ++asked;
            now += 1;
            if (now < silentUntil) return false;
            answer = on();
            return true;
        });
    }
};

static void arrival()
{
    unsigned worst = 0, worstOff = 0;
    for (unsigned at = 20000; at < 23100; at += 7) {
        Machine m;
        m.plugged = at;
        m.charging = at + 4000;         // the SAM says so later than the adapter
        m.unplugged = at + 40000;
        unsigned seen = 0, charged = 0, gone = 0;
        while (m.now < at + 45000) {
            const auto step = m.round();
            if (step == Pace::Seen && m.was) { assert(!seen); seen = m.now; }
            if (step == Pace::Seen && !m.was) { assert(!gone); gone = m.now; }
            if (step == Pace::Charging) { assert(!charged); charged = m.now; }
            assert(step != Pace::Settled);
            m.pause();
        }
        assert(seen >= at && charged >= m.charging && gone >= m.unplugged);
        if (seen - at > worst) worst = seen - at;
        if (gone - m.unplugged > worstOff) worstOff = gone - m.unplugged;
        assert(charged - m.charging <= 1050);
    }
    assert(worst <= 520 && worstOff <= 520);
    // Quiet otherwise: one full reading in three seconds, and five short questions.
    Machine m;
    for (const unsigned begin = m.now; m.now < begin + 300000;) { assert(m.round() == Pace::None); m.pause(); }
    assert(m.rounds >= 99 && m.rounds <= 100 && m.asked <= 5 * m.rounds);
    // A SAM that does not answer is not asked more often than before.
    m = {};
    m.silentUntil = UINT32_MAX;
    for (const unsigned begin = m.now; m.now < begin + 300000;) { m.round(); m.pause(); }
    assert(m.asked == m.rounds && m.rounds >= 99);
    // The end of the machine is not missed, at any moment of the pause.
    for (unsigned n = 1; n <= 6; ++n) {
        unsigned left = n;
        assert(watch(3000, false, [&](unsigned) { return !--left; }, [](bool &) { return true; }) && !left);
    }
}

static void settled()
{
    // A full battery is not charged: said once, after a quarter of a minute.
    Machine m;
    m.plugged = 20000;
    m.charging = UINT32_MAX;
    unsigned at = 0;
    while (m.now < 80000) {
        const auto step = m.round();
        assert(step != Pace::Charging);
        if (step == Pace::Settled) { assert(!at); at = m.now; }
        m.pause();
    }
    assert(at >= m.pace.since + Pace::settleMs && at < m.pace.since + Pace::settleMs + 1100 && m.pace.pause() == Pace::restMs);
    // Charged from the first moment: nothing more to say.
    Pace p{};
    assert(p.look(true, true, 2, 1000) == Pace::Seen && p.look(false, true, 2, 2000) == Pace::None && p.look(false, true, 1, 60000) == Pace::None);
}

static void shown()
{
    View v{};
    // Full, with the 3 mA that the SAM calls discharging, and a little below it for as long as the charger is there.
    v.look(true, 1, 100, 1000);
    assert(v.full && !v.charging);
    v.look(true, 2, 99, 2000);
    assert(v.full && !v.charging);
    v.look(true, 1, 98, 3000);
    assert(v.full);
    v.look(true, 2, 97, 4000);
    assert(!v.full && v.charging);
    v.look(true, 2, 100, 5000);             // still being charged: not yet
    assert(!v.full && v.charging);
    v.look(true, 0, 100, 6000);
    assert(v.full && !v.charging);
    v.look(false, 1, 100, 7000);
    assert(!v.full && !v.charging);
    v.look(true, 1, 99, 8000);              // the charger again, nothing charged yet: neither
    assert(!v.full && !v.charging);
    // The journal of 27.3-0.0.9: back and forth every few seconds at 99 %.
    unsigned now = 10000, changes = 0;
    bool before = v.charging;
    for (unsigned state : {2, 1, 2, 1, 2, 1, 1, 2, 1, 2, 1, 2, 1, 1, 1, 1, 2}) {
        v.look(true, state, 99, now += 3000);
        changes += v.charging != before;
        before = v.charging;
    }
    assert(changes == 1 && v.charging);
    // Really not charged any more: after half a minute.
    const unsigned begin = now += 3000;
    for (; v.charging; now += 3000) v.look(true, 1, 90, now);
    assert(now - 3000 - begin == View::holdMs);
    v.look(true, 2, 90, now);
    v.look(true, 8, 80, now + 3000);        // limited on purpose: at once
    assert(!v.charging && !v.full);
    v.look(true, 2, 80, now + 6000);
    v.look(false, 1, 80, now + 9000);       // unplugged: at once
    assert(!v.charging);
    v.look(false, 2, 80, now + 12000);      // without a charger nothing is charged
    assert(!v.charging);
}

static void notices()
{
    Notice n{};
    unsigned told = 0;
    for (unsigned now = 5000; now < 305000; now += 3000) told += n.due(99, now);
    assert(told == 10);
    assert(n.due(98, 305001) && !n.due(98, 305002) && n.due(99, 305003));
    // Over the end of the clock's 32 bits.
    n = {};
    assert(n.due(1, UINT32_MAX - 1000) && !n.due(1, 1000) && n.due(1, 29000));
}

static void empty()
{
    auto after = [](std::initializer_list<unsigned> percents, bool external, unsigned limit, unsigned now) {
        Last l{};
        unsigned n = 0, at = 0;
        for (unsigned p : percents) {
            ++n;
            if (l.look(external, p, limit, now += 3000)) { assert(!at); at = n; }
        }
        return at;
    };
    assert(after({5, 4, 3, 2, 2, 2, 2, 1}, false, 2, 200000) == 6);     // once, at the third in a row
    assert(after({2, 2, 3, 2, 2, 3, 2, 2}, false, 2, 200000) == 0);
    assert(after({0, 0, 0}, false, 2, 200000) == 3);
    assert(after({2, 2, 2, 2, 2, 2}, true, 2, 200000) == 0);            // on the charger never
    assert(after({2, 1, 0, 0, 0, 0}, false, 0, 200000) == 0);           // switched off
    assert(after({3, 3, 3, 3}, false, 2, 200000) == 0);
    // Started with an empty battery: two minutes to bring the charger.
    Last l{};
    unsigned now = 6000;
    while (!l.look(false, 1, 2, now)) now += 3000;
    assert(now == Last::earliestMs);
    l = {};
    for (now = 6000; now < 90000; now += 3000) assert(!l.look(false, 1, 2, now));
    for (; now < 300000; now += 3000) assert(!l.look(true, 1, 2, now));
}

int main()
{
    arrival();
    settled();
    shown();
    notices();
    empty();
    assert(milliampHours(54360, 0, 7740) == 7023 && milliampHours(5000, 1, 0) == 5000 && !milliampHours(54360, 0, 0) &&
           !milliampHours(UINT32_MAX, 0, 7740) && !milliampHours(0, 1, 7740));
}
