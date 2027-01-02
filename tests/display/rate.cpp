// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// PanelRate.h against a panel that behaves as the Surface's was measured, and
// against others that must be left alone: registers that a flush takes over at
// the next refresh, counters of lines and frames that run by the timing that is
// in force, and a link whose numbers must agree with the interface's.
#include "../../drivers/display/PanelRate.h"
#include "../../drivers/display/PanelStill.h"
#include "../../drivers/display/FollowProof.h"
#include "../../drivers/display/PanelClock.h"
#include "../../drivers/display/DisplayMap.h"
#include <cassert>
#include <cstdio>
#include <map>
using namespace m7;

struct Panel {
    std::map<unsigned, unsigned> r, l;
    double ns = 5e9;
    unsigned lines = 3904, frames = 7, writes = 0, tears = 0;
    double line0 = 5e9;
    bool pending = false, off = false, held = false;
    // What may go wrong.
    bool stuck = false, dries = false, standing = false, always = true;     // ALWAYS: as on the Surface
    double lineNs = 4278.8;
    unsigned minimum = 0;           // of lines of blank that it needs before it runs dry
    // Longer refreshes (PanelStill.h): the words in force, what the panel was told, and what may go wrong with it.
    unsigned most = 0, dpcd = 0x01017777;
    // FollowProof.h: the lines stop at the end of the usual refresh; a new length is not taken, or is taken at once; the next refresh after a long one is too long.
    bool halts = false, rigid = false, live = false, lazy = false;
    bool follows = false, deaf = false, short_ = false, blunt = false, looses = false, drops = false, thirsty = false, sticky = false;
    bool follow(bool on) { run(900); if (deaf && on) return false; follows = on; return true; }
    unsigned sink() { run(700); return dpcd; }
    unsigned length0() const { return sticky ? lines + 40 : lines; }
    unsigned length()
    {
        if (sticky && most && !(r[0x39270] & 1)) return lines + 40;
        return (r[0x39270] & 1) && most && !short_ ? most : lines;
    }
    using Rate = PanelRate<Panel>;
    explicit Panel(unsigned begin = (1976u << 16) | 80)
    {
        r[0x39000] = 1; r[Rate::config] = 0; r[Rate::hsync] = 99614724; r[Rate::period] = 5934080; r[Rate::pulse] = 12160;
        r[Rate::start] = 3015760; r[Rate::end] = 5934079; r[Rate::fetch] = 0; r[Rate::active] = 0x20; r[Rate::flush] = 0;
        r[Rate::countEnable] = 0;
        l[Rate::linkTotal] = (3904u << 16) | 3040; l[Rate::linkStart] = begin; l[Rate::linkActive] = (1920u << 16) | 2880;
    }
    void run(double us)
    {
        ns += us * 1000;
        while (ns - line0 >= length() * lineNs) {
            line0 += length() * lineNs;
            if ((r[0x39270] & 1) && !follows) dpcd = 0;
            if ((r[0x39270] & 1) && looses) dpcd &= ~0x01000000u;
            if ((r[0x39270] & 1) && thirsty) r[0x14] |= 1u << 22;
            if (standing) return;
            ++frames;
            if (pending && !stuck) {
                pending = false; r[Rate::flush] &= ~(1u << 31);
                lines = r[Rate::period] / 1520;
                if (!rigid || !most) most = r[0x3927c] / 1520;
                assert(r[Rate::end] == r[Rate::period] - 1 && r[Rate::start] == 1520 * (lines - 1920) + 80);
                if (dries && lines == 1952) r[0x14] |= 1u << 22;
            }
            // The link and the interface must be of one mind, or the panel shows nothing.
            if ((l[Rate::linkTotal] >> 16) != lines) ++tears;
        }
    }
    unsigned get(unsigned off)
    {
        assert(surface6::DisplayMap::covers(surface6::DisplayMap::dpu + off));
        run(0.4);
        const bool counts = always || (r[Rate::countEnable] & 3) == 3;
        if (off == Rate::frame) return counts ? frames : 0;
        if (off == Rate::line) { const unsigned l = counts ? unsigned((ns - line0) / lineNs) : 0; return halts && l >= lines ? lines - 1 : l; }
        return r[off];
    }
    void set(unsigned off, unsigned v)
    {
        assert(surface6::DisplayMap::covers(surface6::DisplayMap::dpu + off));
        run(0.1);
        ++writes;
        if (off == 0x18) { r[0x14] &= ~v; return; }
        if (off == 0x39270 && blunt && !v && (r[off] & 1)) {       // only the end of the long one ends it
            const double left = length() * lineNs - (ns - line0);
            run(left / 1000 + 0.2);
        }
        // A long refresh that is behind its lines ends here.
        if (off == 0x39270 && !v && (r[off] & 1) && ns - line0 > lines * lineNs) line0 = ns - length0() * lineNs;
        if (off == 0x3927c && drops) v = 0;
        r[off] = v;
        if (off == 0x3927c && live && most) {
            most = v / 1520;
            assert(!(r[0x39270] & 1) || ns - line0 < most * lineNs);        // what happens beyond the new end is not known
        }
        if (off == 0x39270 && lazy && !v && ns - line0 < lines * lineNs) line0 += 300 * lineNs;
        if (off == Rate::countEnable) assert(!always);
        if (off == Rate::flush) { assert(v == 1u << 31 && r[Rate::intfFlush] == 0x20); pending = true; }
        if (off == Rate::period) assert(held && unsigned((ns - line0) / lineNs) < 14);
    }
    unsigned link(unsigned off) { assert(surface6::DisplayMap::covers(0xaf6d000 + off)); run(0.4); return l[off]; }
    void setLink(unsigned off, unsigned v) { run(0.1); ++writes; l[off] = v; assert(held); }
    unsigned now() const { return unsigned(ns / 1000); }
    void spin() { run(5); }
    void pause() { run(50); }
    void sleep(unsigned ms) { run(ms * 1000. + 300); }
    bool hold() { const bool was = !held; held = true; return was; }
    void release(bool on) { held = !on; }
};
using Rate = PanelRate<Panel>;

// Refused, with not one register written.
template<class F> static unsigned refused(F spoil)
{
    Panel p; spoil(p);
    Rate r{p};
    const unsigned why = r.inspect();
    assert(why && !p.writes);
    return why;
}
int main()
{
    // 27.3-0.9.13: what the system is told of a refresh is what a journal's PanelClock has measured, and what the change to that rate looks for.
    for (unsigned hz : {60u, 90u, 120u}) {
        const double ns = PanelClock::refresh(hz), lines = Rate::linesOf(hz);
        assert(ns && Rate::right(unsigned(1e12 / ns), hz) && ns / lines > 4278.7 && ns / lines < 4278.8);
    }
    assert(!PanelClock::refresh(75));

    for (unsigned begin : {(1976u << 16) | 80, (1984u << 16) | 80, (1960u << 16) | 48, (16u << 16) | 80}) {
        Panel p(begin);
        Rate r{p};
        assert(r.inspect() == RateWhy::Fine && !p.writes);
        assert(r.fast.period == 1520 * 1952 && r.fast.start == 1520 * 32 + 80 && r.fast.end == 2967039);
        assert(r.fast.total == ((1952u << 16) | 3040) && (r.fast.begin & 0xffff) == (begin & 0xffff));
        const unsigned blank = (begin >> 16) > 1952 ? (begin >> 16) - 1952 : begin >> 16;
        assert(r.fast.begin >> 16 == blank && blank >= 8 && blank <= 32);
        assert(r.change(r.fast) == RateWhy::Fine && p.lines == 1952 && !r.dry());
        const unsigned fast = r.measure(400);
        assert(Rate::right(fast, 120) && !Rate::right(fast, 60) && fast > 119600 && fast < 119850);
        const unsigned tears = p.tears;     // of the one refresh at which it changes
        assert(tears <= 1);
        assert(r.change(r.slow) == RateWhy::Fine && p.lines == 3904 && Rate::right(r.measure(300), 60));
        assert(p.tears <= tears + 1 && r.read() == r.slow && p.l[Rate::linkStart] == begin);
        assert(r.change(r.fast) == RateWhy::Fine && r.change(r.fast) == RateWhy::Fine);
        // 27.3-1.1.8: 90 Hz, from either and back. The lines that are more than at 120 are where the firmware has them at 60; three refreshes are within 30 Hz.
        assert(r.mid.period == 1520 * 2602 && r.mid.start == 1520 * 682 + 80 && r.mid.end == 1520 * 2602 - 1 && 3 * Rate::midLines <= 2 * Rate::slowLines);
        assert(r.mid.begin == ((begin >> 16) > 1952 ? begin - (1302u << 16) : begin) && &r.timing(90) == &r.mid);
        for (const auto *from : {&r.fast, &r.slow}) {
            assert(!r.change(*from) && !r.change(r.mid) && p.lines == 2602 && !r.dry());
            const unsigned mid = r.measure(400), before = p.tears;
            assert(Rate::right(mid, 90) && !Rate::right(mid, 120) && !Rate::right(mid, 60) && mid > 89700 && mid < 89950);
            assert(!r.change(*from) && p.tears <= before + 1);
        }
        assert(!r.change(r.fast));
    }
    assert(refused([](Panel &p) { p.r[0x39000] = 0; }) == RateWhy::Off);
    assert(refused([](Panel &p) { p.r[Rate::hsync] = 0x05e80010; }) == RateWhy::Timing);        // upstream's panel
    assert(refused([](Panel &p) { p.r[Rate::period] = 1520 * 1952; }) == RateWhy::Timing);
    assert(refused([](Panel &p) { p.r[Rate::end] -= 8; }) == RateWhy::Timing);
    assert(refused([](Panel &p) { p.r[Rate::fetch] = 100; }) == RateWhy::Fetch);
    assert(refused([](Panel &p) { p.r[Rate::config] = 1u << 31; }) == RateWhy::Fetch);
    assert(refused([](Panel &p) { p.r[Rate::active] = 1; }) == RateWhy::Route);
    assert(refused([](Panel &p) { p.l[Rate::linkTotal] = 0; }) == RateWhy::Link);
    assert(refused([](Panel &p) { p.l[Rate::linkActive] = ~0u; }) == RateWhy::Link);
    assert(refused([](Panel &p) { p.l[Rate::linkStart] = (900u << 16) | 80; }) == RateWhy::Blank);
    assert(refused([](Panel &p) { p.l[Rate::linkStart] = (1976u << 16) | 200; }) == RateWhy::Blank);
    {   // Counters that have to be started.
        Panel p; p.always = false; Rate r{p};
        assert(!r.inspect() && !r.change(r.fast) && p.r[Rate::countEnable] == 3 && Rate::right(r.measure(400), 120));
    }
    {   // A flush under way is not touched.
        Panel p; Rate r{p}; assert(!r.inspect());
        p.r[Rate::flush] = 3;
        assert(r.change(r.fast) == RateWhy::Busy && !p.writes);
    }
    {   // Counters that stand: nothing of the timing is written, and the way back still is.
        Panel p; Rate r{p}; assert(!r.inspect());
        p.standing = true; p.always = false;
        assert(r.change(r.fast) == RateWhy::Edge && r.read() == r.slow);
        p.standing = false;
    }
    {   // Not taken over, then forced back.
        Panel p; Rate r{p}; assert(!r.inspect());
        p.stuck = true;
        assert(r.change(r.fast) == RateWhy::Latch);
        p.stuck = false;
        assert(r.change(r.slow, true) == RateWhy::Fine && p.lines == 3904 && r.read() == r.slow);
    }
    {   // The display engine runs dry with the short blank.
        Panel p; p.dries = true; Rate r{p}; assert(!r.inspect());
        const unsigned why = r.change(r.fast);
        assert(why == RateWhy::Underrun && r.bad);
        assert(r.change(r.slow, true) == RateWhy::Fine && !r.dry());
    }
    {   // A panel whose lines are slower than thought is not at 120 Hz.
        Panel p; p.lineNs = 4600; Rate r{p}; assert(!r.inspect() && !r.change(r.fast));
        assert(!Rate::right(r.measure(400), 120));
    }
    // 27.3-0.2.1: a picture that stands. What each fault is called, and that nothing stays changed after one.
    auto prove = [](auto spoil, bool fast = true) {
        Panel p; Rate r{p};
        assert(!r.inspect() && (!fast || !r.change(r.fast)));
        spoil(p);
        PanelStill<Panel> still;
        const unsigned why = still.prove(p, r);
        assert(!(p.r[0x39270] & 1) && p.follows == !why && (why == StillWhy::Busy || p.r[0x39274] == 0));
        if (!why) {
            assert(still.within(still.milli, 29932) && still.cutUs < 100 && Rate::right(still.back, fast ? 120 : 60));
            // The user's change of the rate afterwards.
            assert(!r.change(fast ? r.slow : r.fast) && !r.change(fast ? r.fast : r.slow) && Rate::right(r.measure(300), fast ? 120 : 60));
        }
        return why;
    };
    assert(prove([](Panel &) {}) == StillWhy::Fine);
    assert(prove([](Panel &) {}, false) == StillWhy::Fine);
    assert(prove([](Panel &p) { p.r[Rate::flush] = 3; }) == StillWhy::Busy);
    assert(prove([](Panel &p) { p.deaf = true; }) == StillWhy::Told);
    assert(prove([](Panel &p) { p.stuck = true; }) == StillWhy::Latch);
    assert(prove([](Panel &p) { p.drops = true; }) == StillWhy::Kept);
    assert(prove([](Panel &p) { p.short_ = true; }) == StillWhy::Long);
    assert(prove([](Panel &p) { p.blunt = true; }) == StillWhy::Cut);
    assert(prove([](Panel &p) { p.looses = true; }) == StillWhy::Lost);
    assert(prove([](Panel &p) { p.thirsty = true; }) == StillWhy::Dry);
    assert(prove([](Panel &p) { p.sticky = true; }) == StillWhy::Back);
    // 27.3-1.1: what following the content takes for granted (FollowProof.h). Afterwards the longest refresh is four steps again, and none is long.
    auto follow = [](auto spoil) {
        Panel p; Rate r{p};
        assert(!r.inspect() && !r.change(r.fast));
        PanelStill<Panel> still;
        assert(!still.prove(p, r));
        spoil(p);
        FollowProof<Panel> proof;
        const double began = p.ns;
        const unsigned why = proof.prove(p, r);
        assert(!(p.r[0x39270] & 1) && p.ns - began < 1.2e9);
        if (why != FollowWhy::Busy && why != FollowWhy::Latch && why != FollowWhy::Kept) assert(p.r[0x3927c] == 4 * 1952 * 1520);
        if (!why) assert(proof.line > 2500 && proof.atOnce > (p.live ? 16000u : 33000u) && proof.atOnce < (p.live ? 17000u : 34000u) && Rate::right(proof.back, 120));
        return why;
    };
    assert(follow([](Panel &) {}) == FollowWhy::Fine);
    assert(follow([](Panel &p) { p.live = true; }) == FollowWhy::Fine);
    assert(follow([](Panel &p) { p.r[Rate::flush] = 3; }) == FollowWhy::Busy);
    assert(follow([](Panel &p) { p.halts = true; }) == FollowWhy::Line);
    assert(follow([](Panel &p) { p.stuck = true; }) == FollowWhy::Latch);
    assert(follow([](Panel &p) { p.drops = true; }) == FollowWhy::Kept);
    assert(follow([](Panel &p) { p.rigid = true; }) == FollowWhy::Length);
    assert(follow([](Panel &p) { p.lazy = true; }) == FollowWhy::Plain);
    assert(follow([](Panel &p) { p.looses = true; }) == FollowWhy::Lost);
    assert(follow([](Panel &p) { p.thirsty = true; }) == FollowWhy::Dry);
    {   // When: a second without a flush, at once over with one, never while something is under way or it is switched off.
        StillClock c{};
        unsigned sent = 5, now = 1000;
        bool isLong = false;
        auto ticks = [&](unsigned n, bool may = true) { bool any = false; for (; n; --n) { now += 8; if (c.tick(sent, may, isLong, 120, now)) { c.began(now); isLong = any = true; } } return any; };
        assert(!ticks(1000));                               // not proven
        c.ready = true;
        assert(!ticks(120) && ticks(2) && c.times == 1);
        assert(!ticks(500) && isLong);                      // it stays, and is asked for once
        ++sent; isLong = false;                             // the engine has ended it with that flush
        assert(!ticks(1) && c.ms >= 4000 && c.ms < 4100 && !c.counting);
        for (unsigned i = 0; i < 40; ++i) { ++sent; assert(!ticks(100)); }      // a film, a caret that blinks
        assert(!ticks(300, false) && !ticks(119) && ticks(3));
        isLong = false; c.off = 1; assert(!ticks(1000));
        c.off = 0; assert(ticks(125) && c.times == 3);
    }
    // The tick follows by the number of lines alone.
    PanelClock c{};
    assert(c.ns() == 16666667);
    c.restart(3904); assert(c.ns() > 16650000 && c.ns() < 16750000);
    c.observe(1000000, 10, 0); c.observe(1000000 + 64 * 16704, 74, 0);
    assert(c.period == 16704000);
    c.restart(1952); assert(!c.period && c.ns() > 8330000 && c.ns() < 8370000);
    c.start = 32;
    c.observe(5000000, 100, 0); c.observe(5000000 + 64 * 8352, 164, 0);
    assert(c.period == 8352000);
    assert(c.next(0, 1920) >= 8350 && c.next(1000, 1920) > 4000 && c.next(1000, 1920) < 4100);
    puts("rate ok");
}
