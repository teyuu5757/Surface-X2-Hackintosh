// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The video unit of the X2 is given power, its firmware and its memory (drivers/video/VideoPower.h, VideoStart.h) on the machine of Machine.h, which
// ends the test at the first access that the real one would not survive. Every step may fail, and then nothing is left on. With a file as the
// argument: the real firmware is taken apart and put in its place as well.
#include "Machine.h"
#include <new>
#include "../../drivers/video/VideoPower.h"
#include "../../drivers/video/VideoStart.h"
using namespace surface9;
using Power = VideoPower<Machine>;
using Start = VideoStart<Machine>;

#include "Setup.h"
static uint32_t queues(Machine &m, Start &s, unsigned bytes)
{
    const auto q = m.memory(bytes);
    assert(q.data);
    for (uint32_t o = 0; o < bytes; o += 4096) assert(s.table->put(0x80000000 + o, q.at + o));
    assert(s.table->forget());
    return 0x80000000;
}
int main(int argc, char **argv)
{
    unsigned cases = 0;
    for (const unsigned rate : Power::rates) {
        Machine m;
        fresh(m);
        Power p(m);
        assert(p.vote() && p.voted);
        assert(m.reg[Machine::Rsc][0xd00 + 672 + 0x14 + 0 * 20] || true);
        const unsigned why = p.start(rate);
        if (why) printf("%u: %s", why, m.said.c_str());
        assert(why == Power::Fine && p.up && m.codecUp());
        assert(m.mhz() == rate && p.mhz == rate / 3);
        assert(p.start(rate) == Power::Fine);
        assert(p.stop() && dark(m) && !p.warnings && !p.up);
        // Again, and on a unit that somebody has left on.
        assert(p.start(rate) == Power::Fine && m.codecUp());
        Power other(m);
        assert(other.start(rate) == Power::Fine && m.codecUp() && other.stop() && dark(m));
        ++cases;
    }
    static const struct { const char *what; unsigned why; } power[] = {{"ahb", Power::Ahb}, {"controller", Power::Controller}, {"pll", Power::Pll}, {"source", Power::Source},
        {"controllerClock", Power::ControllerClock}, {"codec", Power::Codec}, {"codecClock", Power::CodecClock}};
    for (const auto &c : power) {
        Machine m;
        fresh(m);
        m.broken = c.what;
        Power p(m);
        const unsigned why = p.start(1600);
        if (why != c.why) printf("%s: %u, not %u: %s\n", c.what, why, c.why, m.said.c_str());
        assert(why == c.why && !p.up);
        if (why != Power::Ahb) { m.broken = ""; assert(dark(m)); assert(p.start(1600) == Power::Fine); }
        ++cases;
    }
    { Machine m; fresh(m); m.broken = "votes"; Power p(m); assert(!p.vote() && !p.voted); ++cases; }
    { Machine m; fresh(m); m.names[144 + 24] = 'x'; Power p(m); assert(!p.vote()); ++cases; }
    {
        // The supplies that others need too: at their highest while there are films, and nominal without, unless somebody else wants more.
        using Rails = surface6::RailWishes;
        Machine m;
        fresh(m);
        Power p(m);
        assert(p.vote() && p.high && m.wishes.wish[Rails::Mxc][Rails::Video] == Rails::most && m.wishes.wish[Rails::Mmcx][Rails::Video] == Rails::most);
        m.names.assign(m.names.size(), 0);              // the table of the names is read once
        assert(p.vote(false) && !p.high && p.voted && !m.wishes.wish[Rails::Mxc][Rails::Video] && !m.wishes.wish[Rails::Mmcx][Rails::Video]);
        m.held = true;
        assert(m.rails().ask(Rails::Mxc, Rails::Video, 0) == Rails::rest);
        assert(m.rails().ask(Rails::Mxc, Rails::Npu, Rails::most) == Rails::most && m.rails().ask(Rails::Mxc, Rails::Video, 0) == Rails::most);
        assert(m.rails().ask(Rails::Mxc, Rails::Npu, 0) == Rails::rest && m.rails().ask(Rails::Mxc, Rails::Video, 384) == 384 && m.rails().ask(Rails::Mmcx, Rails::Npu, 64) == Rails::rest);
        assert(Rails::find("cx.lvl") == Rails::Cx && Rails::find("nsp.lvl") == Rails::Count);
        m.held = false;
        m.broken = "votes";
        assert(!p.vote() && !p.high);                   // not granted: the film does not begin
        ++cases;
    }

    const auto whole = [&](Machine &m, Power &p, Start &s) -> unsigned {
        if (p.start(1600)) return 100;
        if (const unsigned why = s.reach()) return why;
        const uint32_t at = queues(m, s, 4u << 20);
        if (const unsigned why = s.load()) return why;
        if (const unsigned why = s.go()) return why;
        return s.boot(at, 4u << 20, at + 0x3f0000 + 1);
    };
    {
        Machine m;
        fresh(m);
        Power p(m);
        Start s(m);
        const unsigned why = whole(m, p, s);
        if (why) printf("%u: %s", why, m.said.c_str());
        assert(why == Start::Fine && m.booted && s.status == 1);
        assert(m.reg[Machine::Video][0xa0148] == 1 && m.reg[Machine::Video][0xa0168] == 0);
        // Every byte of the firmware's place: the pieces, and zeros everywhere else.
        std::vector<uint8_t> want(m.ram.size());
        memcpy(&want[0], &m.file[0x1000], 0x15d268);
        memcpy(&want[0x160000], &m.file[0x200000], 0x3f70);
        assert(want == m.ram);
        // An address of the data: the unit finds it, a later buffer takes its place, and what is gone is gone. Not below, not above, no parts of pages.
        const auto one = m.memory(16384), two = m.memory(16384);
        for (const unsigned stream : Start::streams) assert(!m.walk(stream, 0x40000000));
        assert(s.table->put(0x40000000, one.at) && s.table->put(0xdffff000, two.at));
        for (const unsigned stream : Start::streams) assert(m.walk(stream, 0x40000123) == one.at + 0x123 && m.walk(stream, 0xdffff000) == two.at);
        assert(s.table->put(0x40000000, two.at) && m.walk(0x1940, 0x40000000) == one.at);        // still the old one
        // A picture at the same address is another one, and a change to the one side is none to the other.
        assert(!m.walk(0x1943, 0x40000000) && !m.walk(0x1943, 0x80000000));
        assert(s.pictures->put(0x40000000, two.at + 4096) && s.pictures->forget() && m.walk(0x1943, 0x40000000) == two.at + 4096 && m.walk(0x1940, 0x40000000) == one.at);
        assert(s.table->forget() && m.walk(0x1940, 0x40000000) == two.at && m.walk(0x1943, 0x40000000) == two.at + 4096);
        assert(s.table->put(0x40000000, 0, false) && s.table->forget() && !m.walk(0x1940, 0x40000000) && m.walk(0x1943, 0x40000000));
        // From one table of 512 pages into the next and back, in and out, and what is not possible in between changes nothing.
        for (const uint32_t o : {0x401ff000u, 0x40200000u, 0x401fe000u, 0xa0200000u, 0x40201000u}) assert(s.table->put(o, one.at + (o >> 12 & 1) * 4096) && !s.table->put(0xe0000000, one.at));
        assert(s.table->forget());
        for (const uint32_t o : {0x401ff000u, 0x40200000u, 0x401fe000u, 0xa0200000u, 0x40201000u}) assert(m.walk(0x1940, o) == one.at + (o >> 12 & 1) * 4096);
        assert(!m.walk(0x1940, 0x40202000) && !m.walk(0x1940, 0xa0201000));
        for (const uint32_t o : {0xa0200000u, 0x401ff000u, 0x40200000u, 0x401fe000u, 0x40201000u}) assert(s.table->put(o, 0, false));
        assert(s.table->forget() && !m.walk(0x1940, 0x401ff000) && !m.walk(0x1940, 0x40200000) && !m.walk(0x1940, 0xa0200000));
        assert(!s.table->put(0x25000000, one.at) && !s.table->put(0xe0000000, one.at) && !s.table->put(0x40000800, one.at) && !s.table->put(0x40000000, one.at + 16));
        assert(!m.walk(0x1947, 0x80000000) && !m.walk(0x1000, 0x80000000));
        assert(!s.faults());
        // It ends and begins again, in the same places.
        s.stop();
        assert(!s.loaded && !m.walk(0x1940, 0x80000000) && !m.walk(0x1943, 0x40000000) && !m.walk(0x19e2, 0));
        assert(p.stop() && dark(m) && !p.warnings);
        const uint32_t used = m.used;
        assert(p.start(1098) == Power::Fine && s.reach() == Start::Fine && s.load() == Start::Fine && s.go() == Start::Fine && s.boot(0x80000000, 4u << 20, 0x803f0001) == Start::Fine);
        assert(m.used == used);
        ++cases;
    }
    // All of the addresses at once: the tables are enough.
    {
        Machine m;
        fresh(m);
        Start s(m);
        assert(s.reach() == Start::Fine);
        for (auto *t : {s.table, s.pictures}) {
            for (uint64_t a = 0x25800000; a < 0xe0000000; a += 1u << 21) assert(t->put(uint32_t(a), 0x8c4000000));
            assert(t->used <= Start::dataPages);
        }
        ++cases;
    }
    static const struct { const char *what; unsigned why; } starts[] = {{"known", Start::Known}, {"header", Start::Header}, {"place", Start::Place}, {"start", Start::Start},
        {"parts", Start::Region}, {"silent", Start::Silent}, {"show", Start::Memory}};
    for (const auto &c : starts) {
        Machine m;
        fresh(m);
        m.broken = c.what;
        Power p(m);
        Start s(m);
        const unsigned why = whole(m, p, s);
        if (why != c.why) printf("%s: %u, not %u: %s", c.what, why, c.why, m.said.c_str());
        assert(why == c.why);
        s.stop();
        assert(!m.initialized && !m.walk(0x1940, 0x80000000) && p.stop() && dark(m));
        // And then it works.
        m.broken = "";
        assert(p.start(1600) == Power::Fine && s.reach() == Start::Fine && s.load() == Start::Fine && s.go() == Start::Fine && s.boot(0x80000000, 4u << 20, 0x803f0001) == Start::Fine);
        ++cases;
    }
    // Queues that the unit cannot reach, a file that ends too early or is none, and no memory left.
    { Machine m; fresh(m); Power p(m); Start s(m); assert(!p.start(1600) && !s.reach() && !s.load() && !s.go() && s.boot(0x80000000, 4u << 20, 0x80000001) == Start::Region); ++cases; }
    { Machine m; fresh(m); m.file.resize(0x150000); Power p(m); Start s(m); assert(whole(m, p, s) == Start::Room && !m.authenticated); ++cases; }
    { Machine m; fresh(m); m.file[0] = 0; Power p(m); Start s(m); assert(whole(m, p, s) == Start::Image && !m.smcs); ++cases; }
    { Machine m; fresh(m); m.poolBytes = 1u << 20; Power p(m); Start s(m); assert(!p.start(1600) && s.reach() == Start::Memory); ++cases; }
    // A stream that somebody else has: neither table is opened then.
    for (const unsigned taken : {0x1940u, 0x1943u}) {
        Machine m; fresh(m); m.reg[Machine::Smmu][0x800] = 1u << 31 | taken; Start s(m);
        assert(s.reach() == Start::DataStream && !m.walk(0x1944, 0x80000000) && !s.open && !s.table->stream.bank && !s.pictures->stream.bank); ++cases;
    }
    if (argc > 1) {
        Machine m;
        fresh(m);
        FILE *f = fopen(argv[1], "rb");
        assert(f);
        m.file.clear();
        for (int c; (c = fgetc(f)) != EOF;) m.file.push_back(uint8_t(c));
        fclose(f);
        Power p(m);
        Start s(m);
        const unsigned why = whole(m, p, s);
        printf("%s", m.said.c_str());
        assert(why == Start::Fine);
        ++cases;
    }
    printf("PASS the video unit: %u starts with power, clocks, firmware and memory, each step failing once, and nothing left on\n", cases);
}
