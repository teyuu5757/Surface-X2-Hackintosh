// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// PanelRest.h against a panel that sleeps: it keeps hold of its lanes or not, refuses, does not answer, or learns only the third time. Whoever asks the link for
// anything while one of its clocks stands has restarted the machine. Patterns get ready only while the picture's timing runs, as upstream measured.
#include "../../drivers/display/PanelRest.h"
#include "../../drivers/display/DisplayMap.h"
#include "../../drivers/display/Panel.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
using namespace m7;
using surface6::DisplayMap;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

struct Machine {
    using Rest = PanelRest<Machine>;
    using Rate = PanelRate<Machine>;
    std::map<unsigned, unsigned> r, l, c;
    uint8_t d[0x740]{};
    double us = 1000;
    unsigned steps = 0, writes = 0, linkWrites = 0;
    // What the panel has: 0 nothing, 1 clock, 2 symbols. And what is wrong.
    unsigned has = 2, stubborn = 0, deaf = 0, trainings = 0;
    bool rejectMode = false, loseClock = false;
    bool keeps = false, refuses = false, timingStuck = false, timingDead = false, silent = false, sleeps = false, apart = false, forgets = false;

    explicit Machine(bool table = false)
    {
        for (const unsigned at : Rest::clocks) c[at] = 1;
        r[Rate::intf] = 1; r[Rate::vary[0]] = 0; r[Rate::flush] = 0;
        l[Rest::control] = 0x03800001; l[Rest::state] = 0x80; l[Rest::config] = 0x4077 | 1u << 8 | 1u << 10; l[Rest::map] = 0xe4;
        const uint8_t caps[16] = {0x14, 0x1e, 0xc4, 0x81, 1, 0, 1, 0xc0, 2, 0, 2, 0, 0, 0, 0, 0};
        for (unsigned i = 0; i < 16; ++i) d[i] = caps[i];
        const uint8_t set[9] = {0x1e, 0x84, 0, 9, 9, 9, 9, 0x10, 1};
        for (unsigned i = 0; i < 9; ++i) d[0x100 + i] = set[i];
        d[0x10a] = 1;
        d[0x720] = 1; d[0x721] = 2; d[0x724] = 12;
        d[0x600] = 1;
        if (table) { d[0x100] = 0; d[0x115] = 3; d[0x16] = 0x78; d[0x17] = 0x69; }      // 27000 times 0.2 Mbit/s: 5400
    }
    bool clocked() const { for (auto &k : c) if (!(k.second & 1) || k.second >> 31) return false; return true; }
    bool timing() const { return (r.at(Rate::intf) & 1 || timingStuck) && !timingDead; }
    bool sends() const { return l.at(Rest::control) & 1 && l.at(Rest::state) == 0x80 && timing(); }
    void go(double t)
    {
        us += t;
        if (!(l[Rest::control] & 1) || l[Rest::state] == 0) has = 0;    // nothing comes: it lets go
        if (d[0x600] == 2 && !keeps) has = 0;
    }
    // For PanelRate's names.
    unsigned get(unsigned at)
    {
        CHECK(DisplayMap::covers(DisplayMap::dpu + at));
        if (at == Rate::frame) { static unsigned stood; return timing() ? stood = unsigned(us / 8352) : stood; }
        return r.at(at);
    }
    void set(unsigned at, unsigned v) { CHECK(at == Rate::intf && v <= 1); if (!v) CHECK(d[0x600] == 1); r[at] = v; ++writes; }
    unsigned link(unsigned at)
    {
        CHECK(clocked() && DisplayMap::covers(DisplayMap::dp3 + 0x1000 + at));
        if (at != Rest::ready) return l.at(at);
        const unsigned s = l[Rest::state];
        if (!(l[Rest::control] & 1) || !timing()) return 0x8000;
        return s == 0x80 ? 1 : s << 3;
    }
    void setLink(unsigned at, unsigned v)
    {
        CHECK(clocked() && l.count(at) && DisplayMap::covers(DisplayMap::dp3 + 0x1000 + at));
        CHECK(!sleeps || at == Rest::state || d[0x600] == 1);           // a sleeping panel's link is not trained
        l[at] = v; ++linkWrites;                                        // from one pattern to the next in no time: it does not let go
    }
    unsigned clock(unsigned at) { CHECK(DisplayMap::covers(DisplayMap::dispcc + 0x8000 + at)); return c.at(at); }
    void look()
    {
        const unsigned s = l[Rest::state];
        const bool awake = d[0x600] == 1;
        if (awake && s == 1 && d[0x102] == 0x21 && stubborn != 99 && trainings > stubborn) has = has ? has : 1;
        if (awake && has == 1 && ((s == 16 && d[0x102] == 7) || (s == 4 && d[0x102] == 0x23) || (s == 2 && d[0x102] == 0x22))) has = 2;
        const uint8_t lanes = has == 2 ? 0x77 : has ? 0x11 : 0;
        d[0x202] = d[0x203] = lanes;
        d[0x204] = has == 2;
        d[0x205] = awake && has == 2 && sends() && !d[0x102] && !apart;
        d[0x206] = d[0x207] = 0x22;
    }
    bool read(unsigned at, uint8_t *v, unsigned n)
    {
        go(700);
        if (silent || at + n > sizeof(d)) return false;
        look();
        for (unsigned i = 0; i < n; ++i) v[i] = d[at + i];
        return true;
    }
    bool write(unsigned at, const uint8_t *v, unsigned n)
    {
        go(700);
        CHECK((at >= 0x100 && at + n <= 0x109) || (n == 1 && (at == 0x600 || at == 0x10a || at == 0x115 || at == 0x720 || at == 0x721 || at == 0x724)));
        if (silent) return false;
        if (at == 0x721 && rejectMode) { rejectMode = false; return false; }
        if (at == 0x600) { if (deaf) { --deaf; return false; } if (*v == 2 && refuses) return false; sleeps = *v == 2; if (sleeps && forgets) d[0x107] = d[0x720] = d[0x721] = d[0x724] = 0; }
        if (at == 0x102 && *v == 0x21) { ++trainings; CHECK(n == 5 && v[1] == 9 && v[4] == 9); }     // as strong as the firmware had it
        for (unsigned i = 0; i < n; ++i) d[at + i] = v[i];
        return true;
    }
    bool writeLevel(const uint8_t *v, unsigned n)
    {
        CHECK(n == 2);
        if (silent) return false;
        d[0x722] = v[0]; d[0x723] = v[1];
        return true;
    }
    void mark(unsigned s) { CHECK(s < Rest::Steps); ++steps; }
    void pause(unsigned t)
    {
        go(t);
        if (loseClock && !timing()) { c[0xa4] = 0; loseClock = false; }
    }
    unsigned now() const { return unsigned(us); }
    // As the firmware left it, and there is a picture.
    bool whole(const Machine &was) { look(); return r == was.r && l == was.l && d[0x600] == 1 && d[0x205] == 1 && !d[0x102] && d[0x107] == was.d[0x107] && d[0x720] == 1 && d[0x721] == 2 && d[0x724] == 12 && !d[0x722] && !d[0x723] && d[0x10a] == 1 && d[0x100] == was.d[0x100]; }
};
using Rest = Machine::Rest;
using Why = RestWhy;

static unsigned cases;
static void sleeps(unsigned level, bool keeps, bool table, unsigned stubborn, unsigned deaf)
{
    Machine m(table); const Machine was = m; Rest p{m};
    m.keeps = keeps; m.stubborn = stubborn;
    CHECK(p.look() == Why::Fine && !m.writes && !m.linkWrites);
    CHECK(p.mbps == (table ? 5400 : 8100) && p.lanes == 4);
    CHECK(p.down(level) == Why::Fine && m.d[0x600] == 2 && p.asleep && p.quiet == (level == 2));
    CHECK(level == 2 ? !(m.r[Machine::Rate::intf] & 1) && !(m.l[Rest::control] & 1) && !m.l[Rest::state] : m.r == was.r && m.l == was.l);
    m.go(5e6);
    m.deaf = deaf; m.timingStuck = false;
    const unsigned why = p.up();
    if (stubborn >= 3) {
        CHECK(why == Why::Recovery && p.trained == 3 && m.l == was.l && m.r == was.r);
        CHECK(p.up() == Why::Fine);                 // it is asked again later
    } else CHECK(why == Why::Fine);
    CHECK(m.whole(was) && !p.asleep && !p.quiet);
    CHECK(level == 1 && keeps ? !p.trained : p.trained >= 1);
    if (p.trained) CHECK(p.pattern == (table ? 3 : 4));
    ++cases;
}
static void faults()
{
    { Machine m; const Machine was = m; Rest p{m}; m.refuses = true; CHECK(!p.look()); CHECK(p.down(1) == Why::Refused && !p.asleep && m.whole(was)); }
    { Machine m; const Machine was = m; Rest p{m}; m.refuses = true; CHECK(!p.look()); CHECK(p.down(2) == Why::Refused && !p.quiet && m.whole(was)); }
    { Machine m; const Machine was = m; Rest p{m}; m.timingStuck = true; CHECK(!p.look()); CHECK(p.down(2) == Why::Stands && !p.quiet && m.whole(was)); }
    // A clock went while the panel slept: nothing of the link may be touched, and it is asked again once they run.
    for (const unsigned at : Rest::clocks) {
        Machine m; const Machine was = m; Rest p{m};
        CHECK(!p.look() && !p.down(2));
        m.c[at] |= 1u << 31;
        const unsigned before = m.linkWrites;
        CHECK(p.up() == Why::Clock && m.linkWrites == before && p.asleep);
        m.c[at] = 1;
        CHECK(!p.up() && m.whole(was));
    }
    { Machine m; Rest p{m}; CHECK(!p.look() && !p.down(1)); m.silent = true; CHECK(p.up() == Why::Asleep && p.asleep); m.silent = false; CHECK(!p.up()); }
    { Machine m; Rest p{m}; CHECK(!p.look() && !p.down(2)); m.timingDead = true; CHECK(p.up() == Why::Runs); m.timingDead = false; CHECK(!p.up()); }
    // It has forgotten how its light is set. And one that has not is told nothing.
    for (const unsigned level : {1u, 2u}) for (const bool lost : {false, true}) { Machine m; const Machine was = m; Rest p{m}; m.forgets = lost; CHECK(!p.look() && !p.down(level) && !p.up() && m.whole(was)); CHECK(p.forgot == (!lost ? 0u : level == 1 && !p.trained ? 15u : 14u)); }
    // It has the lanes, but not the picture on them.
    { Machine m; const Machine was = m; Rest p{m}; CHECK(!p.look() && !p.down(1)); m.keeps = m.apart = true; CHECK(p.up() == Why::Lost && p.asleep); m.apart = false; CHECK(!p.up() && m.whole(was)); }
    // What is not as it should be is left alone.
    const auto no = [](unsigned want, auto change) { Machine m; change(m); Rest p{m}; CHECK(p.look() == want && !m.writes && !m.linkWrites && m.d[0x600] == 1); ++cases; };
    for (const unsigned at : Rest::clocks) { no(Why::Clock, [&](Machine &m) { m.c[at] = 0; }); no(Why::Clock, [&](Machine &m) { m.c[at] = 1u << 31 | 1; }); }
    no(Why::Picture, [](Machine &m) { m.r[Machine::Rate::intf] = 0; });
    no(Why::Picture, [](Machine &m) { m.timingDead = true; });
    no(Why::Long, [](Machine &m) { m.r[Machine::Rate::vary[0]] = 1; });
    no(Why::Moving, [](Machine &m) { m.r[Machine::Rate::flush] = 1u << 31; });
    no(Why::Link, [](Machine &m) { m.l[Rest::control] &= ~1u; });
    no(Why::Link, [](Machine &m) { m.l[Rest::state] = 0; });
    no(Why::Talk, [](Machine &m) { m.silent = true; });
    no(Why::Lanes, [](Machine &m) { m.d[0x101] = 0x82; });
    no(Why::Lanes, [](Machine &m) { m.has = 1; });
    no(Why::Lanes, [](Machine &m) { m.d[0x100] = 0x21; });
}

// The driver's loop (PanelRestDriver.h) with a clock of its own.
struct Loop {
    Machine m; const Machine was = m; Rest p{m}; RestRule r; unsigned downs = 0, ups = 0, again = 0; bool bright = false;
    unsigned ms() const { return unsigned(m.us / 1000); }
    void wake() { const unsigned from = ms(), why = p.up(); r.came(why, from, ms()); }
    void power(bool dark) { if (r.turn(dark, ms())) { wake(); ++ups; } }
    void turn(bool dark) { power(dark); CHECK(dark || r.broken || (!r.level && m.whole(was))); }
    void run(unsigned forMs)
    {
        const double end = m.us + forMs * 1000.0;
        for (unsigned idle = 0; m.us < end;) {
            CHECK(++idle < 4000);
            const auto what = r.next(ms());
            if (what == RestRule::Down) {
                const unsigned no = bright ? unsigned(Why::Bright) : p.look();
                if (no) { r.later(ms()); continue; }
                const unsigned level = r.wanted, why = p.down(level);
                if (why && (p.asleep || p.quiet)) r.came(why, ms(), ms()); else r.went(level, why, ms());
                ++downs; continue;
            }
            if (what != RestRule::Nothing) { what == RestRule::Up ? ++ups : ++again; wake(); continue; }
            const unsigned left = r.left(ms());
            const double room = end - m.us;
            m.go(left == RestRule::never || left * 1000.0 > room ? room : left * 1000.0 + 1000);
        }
    }
};
static void wrap()
{
    RestRule r;
    const unsigned start = ~0u - 400;
    const auto deadline = [&](unsigned wait, RestRule::Do action) {
        CHECK(r.next(start + wait - 1) == RestRule::Nothing && r.left(start + wait - 1) == 1);
        CHECK(r.next(start + wait) == action && !r.left(start + wait));
    };
    r.wanted = 2;
    r.turn(true, start);
    deadline(RestRule::before, RestRule::Down);
    r.went(2, Why::Fine, start);
    deadline(RestRule::trial, RestRule::Up);
    r.came(Why::Clock, start, start);
    deadline(RestRule::pause, RestRule::Again);
    ++cases;
}

// Four faults of the first version, each with (INJECT) and without what brought it out: one refused write of 0x721 left the light unusable; a way back that failed before the
// panel was at rest was given up for good; a clock that went during a pause met the next access; and a trial that ended early passed by the time that the waking took.
static void review(const char *which, bool inject)
{
    Loop l;
    l.r.wanted = 2;
    l.turn(true);
    if (!strcmp(which, "mode")) {
        surface6::Panel light;
        const uint8_t caps[] = {1, 1, 6};
        l.m.d[0x722] = 4;
        CHECK(light.accept(caps, l.m.d + 0x720) && light.change(l.m, 0));
        l.m.forgets = true;
        l.m.rejectMode = inject;
        l.run(1500);
        CHECK(l.p.asleep && !l.m.d[0x721]);
        // Only the first restore of 0x721 can fail. All later AUX transactions work.
        l.power(false);
        l.run(5000);
        CHECK(!l.m.rejectMode && l.m.d[0x205]);
        for (unsigned i = 0; i < 25 && !light.change(l.m, 1024); ++i) l.run(200);
        CHECK(light.level == 1024 && l.m.d[0x722] == 4);
    } else if (!strcmp(which, "rollback")) {
        // Fail both D3 attempts and the rollback. Restore AUX just before the light request.
        l.m.deaf = ~0u;
        l.run(inject ? 60000 : 1500);
        CHECK(l.r.broken && l.p.quiet && !l.m.sends());
        l.m.deaf = 0;
        l.turn(false);
        l.run(5000);
        CHECK(!l.r.broken && l.m.whole(l.was));
    } else if (!strcmp(which, "clock")) {
        CHECK(!l.p.look());
        l.m.loseClock = inject;
        l.p.down(2);
        CHECK(!l.m.loseClock);
        if (!inject) l.m.c[0xa4] = 0;
        CHECK(l.p.up() == Why::Clock);
        l.m.c[0xa4] = 1;
        CHECK(!l.p.up() && l.m.whole(l.was));
    } else if (!strcmp(which, "trial")) {
        // D0 succeeds immediately, but training takes the wake past ten seconds.
        l.r.wanted = 1;
        l.m.stubborn = 2;
        l.run(1500);
        CHECK(l.r.level == 1);
        const unsigned elapsed = RestRule::trial - (inject ? 50 : 500);
        l.run(elapsed - (l.ms() - l.r.since));
        CHECK(l.ms() - l.r.since == elapsed);
        l.turn(false);
        CHECK(!l.r.proven[1]);
    } else CHECK(false);
    ++cases;
}

static void times()
{
    { Loop l; l.turn(true); l.run(60000); CHECK(!l.downs && !l.m.writes); ++cases; }                        // off: nothing at all
    for (unsigned level = 1; level <= 2; ++level) {
        Loop l; l.r.wanted = level;
        for (unsigned i = 0; i < 50; ++i) { l.turn(true); l.run(900); l.turn(false); l.run(50); }           // dark and lit again at once
        CHECK(!l.downs && !l.m.linkWrites);
        l.turn(true); l.run(3000); CHECK(l.downs == 1 && l.r.level == level); l.turn(false); CHECK(!l.r.proven[level]);      // lit in the trial
        l.turn(true); l.run(8000); CHECK(!l.r.proven[level] && l.r.level);
        l.run(4000); CHECK(l.r.proven[level] && l.ups == 2);                                                // it woke by itself, and all was well
        l.run(3600000); CHECK(l.downs == 3 && l.ups == 2 && l.r.level == level);                            // then it rests, for an hour if need be
        l.r.wanted = 3 - level; l.run(5000); CHECK(l.r.level == 3 - level && l.downs == 4);                 // the other step meanwhile
        l.r.wanted = 0; l.run(100); CHECK(!l.r.level && l.m.whole(l.was)); l.run(60000); CHECK(!l.r.level);
        cases += 5;
    }
    // The level of the light is still on its way, and then it never comes: ten looks, and peace until it is lit again.
    { Loop l; l.r.wanted = 1; l.bright = true; l.turn(true); l.run(600000); CHECK(!l.downs && l.r.looked == 10); l.bright = false; l.turn(false); l.turn(true); l.run(2000); CHECK(l.downs == 1); ++cases; }
    // The panel does not learn: dark or not it is asked again, and sleeps no more in this start.
    { Loop l; l.r.wanted = 2; l.m.stubborn = 7; l.turn(true); l.run(30000); CHECK(l.r.failed && !l.r.broken && l.m.whole(l.was) && l.again == 2 && l.downs == 1); l.turn(false); l.turn(true); l.run(60000); CHECK(l.downs == 1); ++cases; }
    { Loop l; l.r.wanted = 2; l.turn(true); l.run(20000); CHECK(l.r.proven[2] && l.r.level); l.m.stubborn = l.m.trainings + 4; l.turn(false); CHECK(l.r.broken && l.r.failed); l.run(5000); CHECK(!l.r.broken && l.m.whole(l.was)); ++cases; }
    { Loop l; l.r.wanted = 2; l.m.stubborn = 99; l.turn(true); l.run(600000); CHECK(l.r.broken && l.r.tries == RestRule::most && l.r.left(l.ms()) == RestRule::never); ++cases; }
    { Loop l; l.r.wanted = 1; l.m.refuses = true; l.turn(true); l.run(60000); CHECK(l.r.failed && !l.r.level && l.downs == 1 && l.m.whole(l.was)); ++cases; }
    // The system goes down in the dark, PanelRestDriver::end().
    for (const unsigned after : {1500u, 5000u, 11500u, 90000u}) { Loop l; l.r.wanted = 2; l.turn(true); l.run(after); l.r.wanted = 0; if (l.r.level) l.wake(); CHECK(!l.r.level && l.m.whole(l.was)); ++cases; }
    // Anything, in any order. Whenever it is lit and not broken there is a picture (turn()).
    srand(7);
    for (unsigned n = 0; n < 300; ++n) {
        Loop l; l.m.keeps = rand() & 1; l.m.forgets = rand() & 1;
        for (unsigned i = 0; i < 60; ++i) {
            switch (rand() % 6) {
            case 0: case 1: case 2: l.turn(!l.r.dark); break;
            case 3: l.r.wanted = unsigned(rand()) % 3; break;
            case 4: l.m.stubborn = l.m.trainings + unsigned(rand()) % 8 / 4; break;
            case 5: l.m.deaf = unsigned(rand()) % 3; break;
            }
            l.run(unsigned(rand()) % 15000);
        }
        l.m.deaf = 0; l.m.stubborn = 0; l.r.wanted = 0; l.run(40000); l.turn(false); CHECK(l.m.whole(l.was));
        ++cases;
    }
}

int main()
{
    // The word of an earlier start: it rests by itself only if that one had the panel back.
    for (const char *w : {"1 fine  ", "2 fine  ", "1 woke  ", "2 woke  "}) CHECK(RestRule::kept(w));
    for (const char *w : {"2 look  ", "2 stop  ", "2 sleep ", "2 wake  ", "2 train ", "0 fine  ", "3 fine  ", "2fine   ", "", "2", "2 ", "2 f", "2 fin", "2 woe   ", "        "}) CHECK(!RestRule::kept(w));
    for (unsigned level = 1; level <= 2; ++level) for (const bool keeps : {false, true}) for (const bool table : {false, true})
        for (const unsigned stubborn : {0u, 1u, 2u, 3u}) for (const unsigned deaf : {0u, 1u, 3u}) { if (level == 1 && keeps && stubborn) continue; sleeps(level, keeps, table, stubborn, deaf); }
    faults();
    wrap();
    for (const char *which : {"mode", "rollback", "clock", "trial"}) for (const bool inject : {false, true}) review(which, inject);
    times();
    printf("rest: %u cases\n", cases);
}
