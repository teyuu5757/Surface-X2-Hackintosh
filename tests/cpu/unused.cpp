// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/cpu/UnusedParts.h: what the firmware has left on is switched off in Linux's order, and nothing else is touched.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <map>
#include <set>
#include "../../drivers/cpu/UnusedParts.h"
using namespace surface6;

struct Clocks {
    std::map<unsigned, uint32_t> reg;
    std::map<unsigned, unsigned> owner;             // a clock or a domain, and its part
    std::set<unsigned> domains, wrote;
    unsigned waited = 0, never = 0;                 // NEVER: a domain that does not go down
    bool gone = false;                              // nothing answers
    using Parts = UnusedParts<Clocks>;
    explicit Clocks(bool on)
    {
        for (unsigned i = 0; i < Parts::count; ++i) {
            for (const unsigned c : Parts::parts[i].clocks) if (c) { assert(!owner.count(c)); owner[c] = i; reg[c] = on ? 0x08000001 : 0x80000000; }
            for (const unsigned d : Parts::parts[i].domains) if (d) { assert(!owner.count(d)); owner[d] = i; domains.insert(d); reg[d] = on ? 0xfa22f800 : 0xfa22f801; reg[d + 4] = on ? 0x04070000 : 0x00008000; }
        }
    }
    uint32_t get(unsigned at) const { assert(at < Parts::bytes && reg.count(at)); return gone ? UINT32_MAX : reg.at(at); }
    void set(unsigned at, uint32_t v)
    {
        assert(owner.count(at) && !gone && wrote.insert(at).second);        // each once
        const uint32_t changed = reg[at] ^ v;
        assert(changed == 1);
        if (domains.count(at)) {
            assert(v & 1);
            // Its clocks have to stand still by then.
            for (const auto &[a, part] : owner) assert(part != owner[at] || domains.count(a) || !(reg[a] & 1));
            if (at != never) reg[at + 4] = 0x00008000;
        } else assert(!(v & 1));
        reg[at] = v;
    }
    void pause(unsigned us) { waited += us; }
};

int main()
{
    {
        Clocks c(true);
        c.reg[0x77080] = 0x08000000;                // one clock was off already
        UnusedParts<Clocks> p{c};
        p.clear();
        assert(p.ran == 7 && p.off == 7 && !p.stuck && c.waited < 100);
        for (const unsigned d : c.domains) assert(c.wrote.count(d) && c.reg[d + 4] == 0x8000);
        for (const auto &[a, part] : c.owner) { (void)part; if (!c.domains.count(a)) assert(!(c.reg[a] & 1) && c.wrote.count(a) == (a != 0x77080)); }
        // Neither the two USB controllers nor their PHYs, the disk's or the radio's link (gcc-glymur.c).
        for (const unsigned used : {0x3f01cu, 0xe2010u, 0xdb024u, 0x2c024u, 0x88004u, 0xc3004u, 0xd2004u, 0xd3004u}) assert(!c.owner.count(used));
    }
    {   // Off already, or nobody there: nothing is written.
        Clocks c(false), g(true);
        g.gone = true;
        UnusedParts<Clocks> p{c}, q{g};
        p.clear();
        q.clear();
        assert(!p.ran && !p.off && !p.stuck && c.wrote.empty() && !q.ran && !q.off && !q.stuck);
    }
    {   // One that does not go down is told, and the others go.
        Clocks c(true);
        c.never = 0x77008;
        UnusedParts<Clocks> p{c};
        p.clear();
        assert(p.ran == 7 && p.off == 5 && p.stuck == 2 && c.waited >= 2000 && c.waited < 3000);
    }
    puts("PASS the parts that nobody uses: their clocks first, then their power, nothing else touched");
}
