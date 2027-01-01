// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// USB 3 on the other pair of lanes (Usb4Phy.h, turn()): the side changes only while USB 3 is off and held in its reset, what the reset empties comes
// back, nothing of USB4 or DisplayPort is written, and a side on which it does not start is left again.
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include "../../drivers/usb4/Usb4Phy.h"
using namespace surface_usb4;
#define must(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); abort(); } } while (0)

struct Chip {
    std::map<unsigned, unsigned> r;
    unsigned writes = 0, us = 0, starts = 0, bad = 9, slow = 3, polls = 0;          // BAD: a side on which it does not start
    bool held = false, gone = false;
    bool runs() const { return !(r.at(0x1600) & 1) && r.at(0x1640) & 1 && (r.at(0x1644) & 3) == 3; }
    Chip()
    {
        r = {{0, 1}, {4, 0}, {8, 1}, {0xc, 0}, {0x10, 2}, {0x1c, 0x15}, {0x100, 1}, {0x104, 1}, {0x108, 0}, {0x10c, 1}, {0x110, 1}};         // as read on the Surface
        for (const Range &c : common) for (unsigned i = 0; i < c.bytes; i += 4) r[c.from + i] = (c.from / 7 + i * 5 + 3) & 255;
        r[0x1600] = 0; r[0x1614] = 0; r[0x1640] = 1; r[0x1644] = 3;
    }
    uint32_t phyRd(unsigned at)
    {
        if (gone) return UINT32_MAX;
        must(r.count(at));
        if (at == 0x1614) return runs() && r.at(0x10) != bad && ++polls >= slow ? 0 : 1 << 6;
        return r.at(at);
    }
    void phyWr(unsigned at, unsigned v)
    {
        must(r.count(at) && v < 256 && !gone);
        ++writes;
        if (at == 0x10) { must(!runs() && !(r.at(0x1640) & 1) && held && (v == 2 || v == 3)); }
        if (at == 0) must(false);
        const bool ran = runs();
        r[at] = v;
        if (at == 0x1c && (v & 0xc) == 0xc && !held) { held = true; for (unsigned i = 0; i < 0x700; i += 4) r[0x4000 + i] = r[0x5000 + i] = 0; }
        if (at == 0x1c && !(v & 8)) held = false;
        if (!ran && runs()) { ++starts; polls = 0; must(!held && r.at(0x4128) && r.at(0x5128)); }
    }
    void auxWr(unsigned, unsigned, unsigned) { must(false); }
    void udelay(unsigned n) { us += n; must(us < 200000); }
};

int main()
{
    for (const Port &p : port) {
        Chip c;
        const auto was = c.r;
        auto phy = std::make_unique<Phy<Chip>>(c, p);
        must(phy->turn(false) == 0 && !c.writes);                                   // it is so already
        for (unsigned i = 0; i < 6; ++i) {
            const bool over = !(i & 1);
            must(phy->turn(over) == 1 && c.runs() && c.starts == i + 1 && phy->lost > 800);
            must(phy->turn(over) == 0 && c.starts == i + 1);
            auto now = c.r;
            must(now[0x10] == (over ? 3u : 2u));
            now[0x10] = 2;
            must(now == was);
        }
        // It does not start on that side: back on the old one, and said.
        c.bad = 3;
        c.us = 0;
        must(phy->turn(true) == -3 && c.r == was && c.runs() && c.us < 60000);
        c.bad = 9;
        must(phy->turn(true) == 1);
        // USB4 has it, or nobody answers: nothing is written.
        for (const unsigned mode : {4u, 8u, 12u}) {
            Chip d;
            d.r[0] = mode;
            Phy<Chip> q(d, p);
            must(q.turn(true) == -1 && !d.writes);
        }
        Chip d;
        d.gone = true;
        Phy<Chip> q(d, p);
        must(q.turn(false) <= 0 && !d.writes);
    }
    puts("usb4 turn: both ways round, what a reset takes comes back, a side that does not start is left");
}
