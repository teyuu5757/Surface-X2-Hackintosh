// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// platform/PowerLog.h on a model of the arbiter: what is asked of the bus, and what comes of answers that are not the expected ones.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include "../../platform/PowerLog.h"
using namespace surface6;

struct Bus {
    enum Case { Good, Older, Nothing, Silent, Denied } what = Good;
    unsigned regs[0x40000 / 4] = {}, us = 0, commands = 0;
    std::vector<unsigned> table = std::vector<unsigned>(8192);
    unsigned char chip[17][256];
    unsigned core(unsigned at) const
    {
        // The version, and how many pages each of the three buses has. The second one has chips with the same numbers, behind the first one's.
        assert(at == 0 || at == 4 || at == 8 || at == 12);
        if (at > 4) return at == 8 && what != Nothing ? 20 : 0;
        return at ? what == Nothing ? 0 : 300 : what == Older ? 0x70000000 : 0x80050000;
    }
    unsigned map(unsigned at) const { assert(!(at & 3) && at / 4 < 320); return at / 4 >= 300 ? 0x70 + at / 4 - 300 : table[at / 4]; }
    unsigned channel(unsigned at) const { return regs[at / 4]; }
    void channel(unsigned at, unsigned v)
    {
        // Only the command register of a channel, only the read command, only of a page of the record.
        assert(!(at & 0x1f) && v >> 27 == 1 && (v & 7) == 7 && !(v & 0x7fff008));
        ++commands;
        const unsigned served = table[at / 0x20] & 0x1fff, from = v >> 4 & 0xff;
        assert(((served >= 0x70 && served <= 0x7f) || served == 0x191) && from <= 248);
        if (what == Silent) return;
        regs[at / 4 + 2] = what == Denied ? 1 | 1 << 5 : 1;
        memcpy(&regs[at / 4 + 6], chip[served == 0x191 ? 16 : served - 0x70] + from, 8);
    }
    void pause(unsigned n) { us += n; }
};
int main()
{
    static Bus bus;
    for (unsigned p = 0; p < 17; ++p) for (unsigned i = 0; i < 256; ++i) bus.chip[p][i] = (unsigned char)(p * 37 + i);
    // The channels as they may be: other chips' pages, one page twice, with the owner bit, most of the sixteen missing.
    bus.table[3] = 0x174;
    bus.table[17] = 0x80000074;
    bus.table[90] = 0x75;
    bus.table[120] = 0x74;
    bus.table[299] = 0x71;
    bus.table[200] = 0x191;
    bus.table[201] = 0x91;
    uint32_t w[2];
    {
        PowerLog<Bus> log(bus);
        assert(!log.survey() && log.count == 300 && log.version == 0x80050000);
        for (unsigned page : {0x74u, 0x75u, 0x71u}) for (unsigned at = 0; at < 256; at += 8) {
            assert(!log.read(page, at, w) && !memcmp(w, bus.chip[page - 0x70] + at, 8));
        }
        assert(bus.commands == 96 && log.channel[4] == 17 && log.channel[5] == 90 && log.channel[1] == 299);
        // Never beyond the pages it is for, nor one that has no channel.
        assert(log.read(0x70, 0, w) == log.Absent && log.read(0x6f, 0, w) == log.Absent && log.read(0x80, 0, w) == log.Absent && log.read(0x74, 249, w) == log.Absent);
        assert(bus.commands == 96 && log.read(0x91, 0, w) == log.Absent && log.read(0x190, 0, w) == log.Absent);
        assert(!log.read(0x191, 0x10, w) && !memcmp(w, bus.chip[16] + 0x10, 8) && bus.commands == 97);
    }
    memset(bus.regs, 0, sizeof(bus.regs));
    bus.what = Bus::Silent;
    { PowerLog<Bus> log(bus); assert(!log.survey() && log.read(0x74, 0, w) == log.Busy && bus.us == 1000 && !w[0]); }
    memset(bus.regs, 0, sizeof(bus.regs));
    bus.what = Bus::Denied;
    { PowerLog<Bus> log(bus); assert(!log.survey() && log.read(0x74, 0, w) == log.Refused && log.status == 33 && !w[0] && !w[1]); }
    const unsigned asked = bus.commands;
    bus.what = Bus::Older;
    { PowerLog<Bus> log(bus); assert(log.survey() == log.Version && log.read(0x74, 0, w) == log.Absent); }
    bus.what = Bus::Nothing;
    { PowerLog<Bus> log(bus); assert(log.survey() == log.Empty); }
    assert(bus.commands == asked);
    puts("PASS the power chip's record: only read, only its own pages, another arbiter, silence and refusal");
}
