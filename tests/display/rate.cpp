// SPDX-License-Identifier: MIT
// PanelRate.h against a panel that behaves as the Surface's was measured, and
// against others that must be left alone: registers that a flush takes over at
// the next refresh, counters of lines and frames that run by the timing that is
// in force, and a link whose numbers must agree with the interface's.
#include "../../drivers/display/PanelRate.h"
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
        while (ns - line0 >= lines * lineNs) {
            line0 += lines * lineNs;
            if (standing) return;
            ++frames;
            if (pending && !stuck) {
                pending = false; r[Rate::flush] &= ~(1u << 31);
                lines = r[Rate::period] / 1520;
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
        if (off == Rate::line) return counts ? unsigned((ns - line0) / lineNs) : 0;
        return r[off];
    }
    void set(unsigned off, unsigned v)
    {
        assert(surface6::DisplayMap::covers(surface6::DisplayMap::dpu + off));
        run(0.1);
        ++writes;
        if (off == 0x18) { r[0x14] &= ~v; return; }
        r[off] = v;
        if (off == Rate::countEnable) assert(!always);
        if (off == Rate::flush) { assert(v == 1u << 31 && r[Rate::intfFlush] == 0x20 && held); pending = true; }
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
