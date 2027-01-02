// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// platform/SupplyStep.h on a power processor that knows CX with the levels it is given, answers or not, and remembers what it was told.
#undef NDEBUG
#include "../../platform/SupplyStep.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
using surface6::RailWishes;
using surface6::SupplyStep;

struct Board {
    enum Place : unsigned { Rsc };
    std::vector<uint8_t> names = std::vector<uint8_t>(SupplyStep::databaseBytes);
    RailWishes wishes{};
    std::vector<unsigned> told;                 // the levels' numbers, as they came
    unsigned silent = 0, data = 0, address = 0, late = 0, waits = 0;     // LATE: after so many looks
    bool held = false, done = false;
    void put16(unsigned at, unsigned v) { names[at] = uint8_t(v); names[at + 1] = uint8_t(v >> 8); }
    void put32(unsigned at, unsigned v) { put16(at, v & 0xffff); put16(at + 2, v >> 16); }
    explicit Board(std::vector<unsigned> levels, const char *name = "cx.lvl")
    {
        put32(4, 0x0c0330db);
        put16(8, 1); put16(10, 0); put16(12, 24); put16(14, 1);
        strncpy(reinterpret_cast<char *>(&names[144]), name, 8);
        put32(144 + 16, 0x30080); put16(144 + 20, unsigned(2 * levels.size())); put16(144 + 22, 0);
        for (unsigned i = 0; i < levels.size(); ++i) put16(144 + 24 + 2 * i, levels[i]);
    }
    RailWishes &rails() { assert(held); return wishes; }
    void alone(bool on) { assert(held != on); held = on; }
    void pause(unsigned) { ++waits; }
    uint32_t get(Place, uint32_t at) const { assert(held); return !at ? 0x00030000 : done && waits >= late ? 2 : 0; }
    void set(Place, uint32_t at, uint32_t v)
    {
        assert(held);
        const QcomRscLayout l = qcom_rsc_layout(0x00030000);
        const unsigned cmd = 0xd00 + l.tcs_stride;
        if (at == cmd + l.cmd_addr) address = v;
        if (at == cmd + l.cmd_data) data = v;
        if (at == cmd + l.control && v >> 24 & 1) {
            waits = 0;
            assert(address == 0x30080);
            if (silent) --silent; else { done = true; told.push_back(data); }
        }
        if (at == 0xd00 + l.irq_clear) done = false;
    }
};
int main()
{
    // The levels of the X2's list: off, retention, low SVS, SVS, SVS L1, nominal, turbo.
    const std::vector<unsigned> usual = {0, 16, 64, 128, 192, 256, 384, 416};
    Board b(usual);
    SupplyStep s;
    assert(!s.find(b.names.data()) && s.lower == 192);
    assert(!s.set(b, true) && b.told == std::vector<unsigned>{4} && s.level == 192);
    assert(!s.set(b, false) && b.told.back() == 5 && s.level == 256 && !b.wishes.least[RailWishes::Cx]);
    // Somebody who wants more gets it, and the step is still there when he is done; the other supplies know nothing of it.
    assert(!s.set(b, true));
    b.held = true;
    assert(b.wishes.ask(RailWishes::Cx, RailWishes::Npu, RailWishes::most) == RailWishes::most && b.wishes.ask(RailWishes::Cx, RailWishes::Npu, 0) == 192);
    assert(b.wishes.ask(RailWishes::Mxc, RailWishes::Npu, 0) == 256 && b.wishes.now(RailWishes::Mmcx) == 256);
    b.wishes.ask(RailWishes::Cx, RailWishes::Npu, RailWishes::most);
    b.held = false;
    assert(!s.set(b, true) && b.told.back() == 7 && !s.set(b, false) && b.told.back() == 7);
    b.held = true; b.wishes.ask(RailWishes::Cx, RailWishes::Npu, 0); b.held = false;
    // No answer to the way down: nominal is asked for, and it is no success. None to the way up: no success either, and the wish is nominal already.
    b.silent = 1; assert(s.set(b, true) == SupplyStep::Answer && b.told.back() == 5 && !b.wishes.least[RailWishes::Cx]);
    assert(!s.set(b, true));
    b.silent = 1; assert(s.set(b, false) == SupplyStep::Answer && b.told.back() == 4 && !b.wishes.least[RailWishes::Cx]);
    assert(!s.set(b, false) && b.told.back() == 5);
    // An answer that comes in the very last pause is one.
    b.late = 2000; assert(!s.set(b, true) && !s.set(b, false)); b.late = 2001; assert(s.set(b, true) == SupplyStep::Answer); b.late = 0;
    // The step is the next one below, whatever that is, but never below SVS; and where there is none nothing is asked.
    struct { std::vector<unsigned> levels; unsigned why, lower; } others[] = {
        {{0, 128, 192, 224, 256}, 0, 224}, {{0, 64, 128, 256, 384}, 0, 128}, {{0, 64, 256, 384}, SupplyStep::Flat, 0}, {{256, 384}, SupplyStep::Flat, 0}, {{0, 64, 128}, SupplyStep::Flat, 0}};
    for (auto &o : others) {
        Board c(o.levels); SupplyStep t;
        assert(t.find(c.names.data()) == o.why && t.lower == o.lower);
        if (o.why) assert(t.set(c, true) == SupplyStep::Flat && t.set(c, false) == SupplyStep::Flat && c.told.empty());
    }
    Board none(usual, "mx.lvl"); SupplyStep t;
    assert(t.find(none.names.data()) == SupplyStep::Name && t.set(none, true) && none.told.empty());
    puts("supply: ok");
}
