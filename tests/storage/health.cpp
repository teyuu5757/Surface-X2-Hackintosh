// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The disk's account of its state: DiskHealth.h alone, and NvmeDisk::askHealth on the model of a disk. What counts is that nobody waits for it, and that
// whatever comes of it, or does not, the disk goes on as before.
#include "DiskModel.h"
using R = NvmeDisk<Machine>;

static void start(Machine &m, R &r) { m.healthy(); assert(!r.run(Machine::found())); m.lazy = m.told = true; }
static void finish(Machine &m, R &r) { m.lazy = false; r.close(); m.after(r.holds, 7); }
static void works(Machine &m, R &r)
{
    const bool was = m.lazy;
    m.lazy = false;
    for (unsigned i = 0; i < 70; ++i) assert(!r.read(4096 + i, 1));         // once round the queue
    assert(!r.why && !r.rest(R::Deep) && m.restOn && !r.rest(R::Awake) && !m.restOn);
    m.lazy = was;
}

int main()
{
    {
        Machine m;
        m.healthy();
        DiskHealth h;
        assert(h.read(m.healthPage) && h.heat == 379 && h.worn == 2 && h.spare == 100 && h.least == 10 && !h.warning && !h.errors && h.hours == 312 && h.megabytes == 4699999);
        m.healthPage[0] = 4; m.healthPage[5] = 255; put(m.healthPage + 160, 7, 8);
        assert(h.read(m.healthPage) && h.warning == 4 && h.worn == 255 && h.errors == 7);
        // None of these is an account of anything, and the last good one stays as it was.
        const auto bad = [&](const std::function<void(uint8_t *)> &spoil) { m.healthy(); spoil(m.healthPage); assert(!h.read(m.healthPage) && h.errors == 7 && h.heat == 379); };
        bad([](uint8_t *p) { memset(p, 0, 512); });
        bad([](uint8_t *p) { memset(p, 0xff, 512); });
        bad([](uint8_t *p) { put(p + 1, 232, 2); });
        bad([](uint8_t *p) { put(p + 1, 424, 2); });
        bad([](uint8_t *p) { p[3] = 101; });
        bad([](uint8_t *p) { p[4] = 101; });
        bad([](uint8_t *p) { p[0] = 0x80; });
        for (const unsigned at : {32u, 48u, 112u, 128u, 144u, 160u}) bad([at](uint8_t *p) { p[at + 8] = 1; });
        bad([](uint8_t *p) { put(p + 48, 1ULL << 48, 8); });
        bad([](uint8_t *p) { put(p + 128, 1ULL << 32, 8); });
        std::mt19937 dice(7);
        unsigned taken = 0;
        for (unsigned n = 0; n < 20000; ++n) { for (auto &b : m.healthPage) b = uint8_t(dice()); taken += h.read(m.healthPage); }
        assert(!taken);
    }
    {
        HealthPace p;
        assert(!p.due(false, 5) && p.due(true, 5));
        p.asked(5);
        assert(!p.due(true, 6) && !p.due(true, 10004) && p.due(true, 10005) && !p.due(false, 99999));
        p.asked(0xfffffff0u);                       // the clock begins again after 49 days
        assert(!p.due(true, 5) && p.due(true, 10000));
    }
    {
        // As it should be: it goes by itself, requests go on beside it, and it comes whenever it likes.
        Machine m;
        R r(m);
        start(m, r);
        unsigned i, rc;
        assert(!r.healthCame() && !m.healths && r.askHealth() && r.looking() && !r.healthCame() && !r.askHealth());
        assert(r.rest(R::Deep) == R::Refused && !m.restSets);      // the same queue, so not meanwhile
        assert(!r.begin(0, R::Read, 4096, 8) && !r.begin(1, R::Read, 8192, 8));
        m.end(1); m.end(1);
        assert(r.next(i, rc) && !rc && r.next(i, rc) && !rc && !r.next(i, rc) && r.looking() && !r.healthCame());
        m.end(0);
        const unsigned answer = r.answer;
        assert(r.healthCame() && !r.looking() && !r.healthCame() && r.health.heat == 379 && r.health.hours == 312 && m.healths == 1 && r.answer == answer);
        // Not while something is under way: nobody is to wait for a disk that thinks about itself.
        assert(!r.begin(0, R::Read, 4096, 1) && !r.askHealth() && !r.looking());
        m.end(0);
        assert(r.next(i, rc) && !rc && r.askHealth());
        m.end(0);
        assert(r.healthCame() && m.healths == 2);
        for (unsigned n = 0; n < 150; ++n) { assert(r.askHealth()); m.end(0); assert(r.healthCame()); }         // more than twice round its queue
        works(m, r);
        finish(m, r);
    }
    for (int kind = 0; kind < 2; ++kind) {
        // It says no, or something that is no account: once is enough.
        Machine m;
        R r(m);
        start(m, r);
        if (kind) memset(m.healthPage, 0, 512);
        else m.refuse = unsigned(m.commands.size()) + 1;
        assert(r.askHealth());
        m.end(0);
        assert(!r.healthCame() && r.blind() && r.healthWhy == (kind ? R::BadTable : R::Failed) && !r.why && !r.askHealth() && r.health.heat == -1);
        works(m, r);
        assert(m.healths == unsigned(kind));
        finish(m, r);
    }
    for (int kind = 0; kind < 3; ++kind) {
        // It does not answer in two seconds. The disk is not given up for that. Then it answers after all: while nobody looks, in the middle of another
        // question to the same queue, or never.
        Machine m;
        R r(m);
        start(m, r);
        assert(r.askHealth());
        m.us += 1900000;
        assert(!r.healthCame() && r.looking());
        m.us += 200000;
        assert(!r.healthCame() && r.blind() && r.healthWhy == R::Silent && !r.why && r.status != 2);
        unsigned i, rc;
        assert(!r.begin(0, R::Read, 4096, 1));
        m.end(1);
        assert(r.next(i, rc) && !rc && !r.askHealth());
        if (kind == 0) m.end(0);
        if (kind == 2) { m.pending.clear(); m.order.clear(); }
        m.lazy = false;                             // kind 1: both answers come now, the old one first
        works(m, r);
        assert(!r.why && !r.askHealth() && m.healths == (kind < 2));
        finish(m, r);
    }
    for (int next = 0; next < 2; ++next) {
        // Asked in which state it is, it says nothing for two seconds. The answer comes in the middle of the next question, which is not mixed up with it.
        Machine m;
        R r(m);
        start(m, r);
        unsigned now = 9;
        m.lazy = m.told = true;
        assert(r.askState(now) == R::Silent && now == 9 && !r.why);
        m.lazy = m.told = false;
        if (next) { m.stateNow = 3; assert(!r.askState(now) && now == 3); } else assert(r.askHealth() && !r.healthCame() && r.healthCame() && !r.blind());
        assert(!r.askState(now));
        works(m, r);
        finish(m, r);
    }
    {
        // Nothing but this page can be asked for, and nothing else can go to its place.
        Machine m;
        R r(m);
        start(m, r);
        m.lazy = false;
        const unsigned before = unsigned(m.commands.size()), A = DiskHealth::ask, E = DiskHealth::everywhere, H = R::healthAt;
        for (const auto &c : {std::array<unsigned, 7>{E, H, A + 1, 0, 0, 1}, {E, H, A - 1, 0, 0, 1}, {E, H, 1023u << 16 | 2, 0, 0, 1}, {E, H, A | 1u << 15, 0, 0, 1}, {E, H, A, 1, 0, 1}, {E, H, A, 0, 1, 1},
                              {E, H, A, 0, 0, 2}, {1, H, A, 0, 0, 1}, {0, H, A, 0, 0, 1}, {E, 4 * 4096, A, 0, 0, 1}, {E, 0, A, 0, 0, 1}, {E, H + 512, A, 0, 0, 1}, {E, R::dataAt, A, 0, 0, 1}})
            assert(r.ask(0, R::GetLogPage, c[0], c[1], c[2], c[3], c[4], c[5]) == R::Refused);
        assert(r.ask(0, R::Identify, 0, H, 1) == R::Refused && r.ask(1, R::Read, 1, H, 1) == R::Refused && m.commands.size() == before);
        finish(m, r);
    }
    {
        // A disk that stands still altogether is given up by the requests, as ever, and not by this.
        Machine m;
        R r(m);
        start(m, r);
        assert(r.askHealth() && !r.begin(0, R::Read, 4096, 1));
        m.us += 29000000;
        unsigned i, rc;
        assert(!r.healthCame() && r.blind() && !r.next(i, rc) && !r.why);
        m.us += 2000000;
        assert(r.next(i, rc) && rc == R::Silent && r.why == R::Silent && !r.askHealth());
    }
    puts("the disk's state: asked beside everything else, never twice after a no, and nobody waits");
}
