// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// platform/LineWake.h on a clock of its own: a device that sends when it likes, a system that writes, and an interrupt that comes, never
// comes, is lost now and then, or comes without a reason.
#include "../../platform/LineWake.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace surface6;

enum Kind { Good, Deaf, Loses, Storm };
struct World;
struct Io {
    World *w = nullptr;
    void arm(unsigned ms); void cancel(); bool block(); void wake(); void let(bool on);
};
struct World {
    LineWake<Io> wake;
    Kind kind;
    int every = 50;                                                     // Loses: one of so many
    uint64_t us = 1000000, due = 0;                                     // the clock, and the end of the sleep
    bool armed = false, woken = false, open = false;                    // the line is open
    std::vector<uint64_t> comes, kicks;                                 // when something comes, and when the system has something to send
    unsigned waiting = 0, latched = 0, sent = 0, sleeps = 0, lost = 0;
    uint64_t since = 0, worst = 0, worstKick = 0;
    World(Kind k) : kind(k) { wake.io.w = this; }
    void deliver()                                                      // what the engine's line does
    {
        if (!open || !(latched || kind == Storm) || kind == Deaf) return;
        wake.ring();
        assert(!open);
    }
    void pass(uint64_t to)                                              // the time goes on, until somebody wakes the thread
    {
        while (!woken) {
            uint64_t next = to;
            const bool data = !comes.empty() && comes.back() <= next;
            if (data) next = comes.back();
            const bool kick = !kicks.empty() && kicks.back() <= next;
            if (kick) next = kicks.back();
            if (!data && !kick) { us = us < to ? to : us; return; }
            us = us < next ? next : us;
            if (kick) { kicks.pop_back(); ++sent; wake.kick(); worstKick = worstKick > us - next ? worstKick : us - next; continue; }
            comes.pop_back();
            if (!waiting++) since = us;
            if (kind != Loses || rand() % every) latched = 1; else ++lost;
            deliver();
        }
    }
    bool look()                                                         // reads all, and clears what the engine has noted
    {
        const bool some = waiting;
        if (some && us - since > worst) worst = us - since;
        waiting = latched = 0;
        return some;
    }
};
void Io::arm(unsigned ms) { assert(!w->armed && ms); w->armed = true; w->woken = false; w->due = w->us + ms * 1000ull; }
void Io::cancel() { assert(w->armed); w->armed = false; }
bool Io::block() { assert(w->armed); ++w->sleeps; w->pass(w->due); w->armed = false; return !w->woken; }
void Io::wake() { if (w->armed) w->woken = true; }
void Io::let(bool on) { w->open = on; if (on) w->deliver(); }

static World run(Kind kind, unsigned seconds, unsigned everyUs, unsigned writes = 0, int every = 50)
{
    World w(kind);
    w.every = every;
    const uint64_t end = w.us + seconds * 1000000ull;
    for (uint64_t t = w.us; (t += 1 + rand() % (2 * everyUs)) < end;) w.comes.insert(w.comes.begin(), t);
    for (unsigned i = 0; i < writes; ++i) w.kicks.insert(w.kicks.begin(), w.us + (end - w.us) * i / writes);
    w.wake.begin(w.us / 1000);
    while (w.us < end) {
        w.us += 20;                                                     // the loop's own work
        w.wake.rest(w.us / 1000, 5, false, false, [&] { return w.look(); });
        w.us += 3;
        (void)w.look();
    }
    return w;
}

int main()
{
    srand(11);
    {   // It comes: after the first fifty it is relied on, nothing waits, and a quiet line costs four looks a second.
        auto w = run(Good, 60, 100000);
        assert(w.wake.trust.relies() && !w.wake.trust.missed && w.wake.rounds > 400 && w.worst < 200);
        auto q = run(Good, 20, 1000);
        q.sleeps = 0;
        const uint64_t end = q.us + 100000000;
        while (q.us < end) { q.us += 20; q.wake.rest(q.us / 1000, 10, false, false, [&] { return q.look(); }); }
        assert(q.sleeps > 380 && q.sleeps < 420);
        q.sleeps = 0;                                                   // unless there is something to wait for soon
        for (unsigned i = 0; i < 100; ++i) { const uint64_t from = q.us; q.wake.rest(q.us / 1000, 1, true, false, [&] { return q.look(); }); assert(q.us - from <= 1000); }
    }
    {   // What the system writes ends the sleep, relied on or not, also when it comes between two sleeps.
        auto w = run(Good, 60, 100000, 5000);
        assert(w.wake.trust.relies() && w.sent == 5000 && w.worstKick < 100);
        World v(Good);
        v.wake.kick();
        const uint64_t from = v.us;
        v.wake.rest(1, 250, false, false, [&] { return v.look(); });
        assert(v.us == from);
    }
    {   // It never comes: as before, and nothing waits longer than it did.
        auto w = run(Deaf, 60, 2000);
        assert(w.wake.trust.phase == LineTrust::Over && w.worst <= 5100);
        auto slow = run(Deaf, 60, 100000);
        assert(!slow.wake.trust.relies() && slow.worst <= 5100);
    }
    {   // One of fifty is lost: found by the next one, or by the look four times a second. One of four: that is not to be relied on.
        auto w = run(Loses, 600, 100000);
        assert(w.lost > 20 && w.worst <= 250100);
        auto bad = run(Loses, 600, 100000, 0, 4);
        assert(bad.wake.trust.phase == LineTrust::Over && bad.worst <= 250100);
    }
    {   // It comes all the time without a reason: shut off for good, and the thread has never been kept from its work.
        auto w = run(Storm, 60, 100000);
        assert(w.wake.trust.phase == LineTrust::Over && !w.open && w.worst <= 5100);
    }
    {   // What came before has not been taken away: nothing is read, nothing may ring, and it rests as told.
        World w(Good);
        w.wake.begin(1000);
        w.comes = {w.us + 10};
        const uint64_t from = w.us;
        w.wake.rest(1000, 5, false, true, [&]() -> bool { assert(false); });
        assert(w.us - from == 5000 && !w.open && !w.wake.rang);
    }
    puts("PASS a thread that sleeps until something comes: nothing waits, nothing is lost, four looks a second on a quiet line, and a line that is not to be relied on");
}
