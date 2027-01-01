// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The second picture's way through the display engine (drivers/display/ScreenPipe.h), on a model of its registers: whatever lies in a hole ends the
// test as it ends the machine, and so does every write to a part of the panel's.
#include <map>
#include <memory>
#include <set>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../drivers/display/DisplayMap.h"
#include "../../drivers/display/ScreenPipe.h"
using surface6::DisplayMap;
using surface6::ScreenMode;
#define must(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); abort(); } } while (0)

struct Engine {
    std::map<unsigned, unsigned> r, v;
    std::set<unsigned> written;
    m7::ScreenPipe<Engine> pipe{*this};
    unsigned us = 0, refresh = 16667, writes = 0, taken = 0;
    bool stands = false;
    Engine()
    {
        // The panel's part as it runs: VIG0 and VIG1 on both mixers, the pointer in DMA0.
        r[0x150fc] = r[0x1512c] = 0x30001; r[0x150f4] = 0x20; r[0x39000] = 1;
        for (unsigned p : {0x4000u, 0x24000u}) for (unsigned at : {0x330u, 0x60u, 0x64u, 0x68u, 0x6cu, 0x74u, 0x78u, 0x134u, 0x38u, 0x44u, 0x48u}) r[p + at] = p + at + 1;
        r[0x4030] = 0x236ff; r[0x4034] = 0x03020001;
        v[0xb0] = 0x20202020; v[0xb8] = 0x40000000; v[0x200] = 0xffff;
        r[0x46014] = r[0x47014] = 0x1234;
    }
    static bool ours(unsigned a)
    {
        const unsigned block = a & ~0xfffu;
        return a == 0x18 || block == 0x16000 || block == 0x46000 || block == 0x47000 || block == 0x4f000 || (a >= 0x8000 && a < 0xc000) || (a >= 0x28000 && a < 0x2a000) || block == 0x34000 || block == 0x38000;
    }
    unsigned get(unsigned a) { must(DisplayMap::covers(DisplayMap::dpu + a)); return r[a]; }
    void set(unsigned a, unsigned x)
    {
        must(DisplayMap::covers(DisplayMap::dpu + a) && ours(a));
        ++writes;
        written.insert(a);
        if (a == 0x18) { must(x == 1u << 20 || x == 1u << 24); r[0x14] &= ~x; return; }
        // Nothing of a reader is changed that is fetched and not flushed since: it would tear. The address, the size and the place count with the flush.
        r[a] = x;
    }
    unsigned busGet(unsigned a) { must(DisplayMap::covers(0xaeb0000 + a)); return v[a]; }
    void busSet(unsigned a, unsigned x)
    {
        must(a == 0xb8 || a == 0xbc || a == 0x200);
        if (a == 0x200) must((x | 0x1300) == (v[a] | 0x1300)); else must(!((v[a] ^ x) & v[a]));      // nobody else's brakes, and no limit that was there
        v[a] = x;
    }
    void pause(unsigned n) { us += n; if (!stands && us >= refresh) { us = 0; vsync(); } }
    void vsync() { if (r[pipe.intf] & 1 && r[0x16018]) { r[0x16018] = 0; ++taken; } }
};
static ScreenMode mode(unsigned w, unsigned h, unsigned ht, unsigned vt, unsigned khz)
{
    return {khz, uint16_t(w), uint16_t(w + 48), uint16_t(w + 80), uint16_t(ht), uint16_t(h), uint16_t(h + 3), uint16_t(h + 8), uint16_t(vt), false, true};
}
int main()
{
    unsigned modes = 0, places = 0;
    const ScreenMode all[] = {mode(3840, 2160, 4400, 2250, 297000), mode(3840, 2160, 4000, 2222, 533280), mode(1920, 1080, 2200, 1125, 148500), mode(2560, 1440, 2720, 1481, 241500)};
    for (const ScreenMode &m : all) for (const unsigned interface : {0u, 4u}) {
        auto e = std::make_unique<Engine>();
        auto &p = e->pipe;
        const auto before = e->r;
        const unsigned at = 0xe0020000, row = m.width * 4u;
        must(p.free() && !p.begin(m, interface, at, row) && !p.free() && p.runs);
        const unsigned I = interface ? 0x38000 : 0x34000;
        for (const auto &[a, x] : before) if (!Engine::ours(a)) must(e->r[a] == x);
        for (const unsigned a : e->written) must((a & ~0xfffu) != (interface ? 0x34000u : 0x38000u));
        // Two halves, side by side, from one picture; each reader as urgent as the panel's.
        const unsigned half = m.width / 2u, size = unsigned(m.height) << 16 | half;
        for (const unsigned v : {0x8000u, 0xa000u}) {
            const unsigned x = v == 0xa000 ? half : 0;
            must(e->r[v] == size && e->r[v + 0xc] == size && e->r[v + 8] == x && e->r[v + 0x10] == x && e->r[v + 0x14] == at && e->r[v + 0x24] == row);
            must(e->r[v + 0x30] == 0x236ff && e->r[v + 0x34] == 0x03020001 && e->r[v + 0x68] == 0x4069 && e->r[v + 0x330] == 0x4331 && e->r[v + 0xa04] == 1u << 14);
        }
        for (const unsigned l : {0x46000u, 0x47000u}) {
            must(e->r[l + 0x14] == 0xc0c0 && e->r[l + 0x44] == 0x4342 && e->r[l + 0x48] == 0x03ff0000 && e->r[l + 4] == size && e->r[l] == (l == 0x47000u ? 1u << 31 : 0));
            for (unsigned n = 1; n < 11; ++n) must(e->r[l + 0x44 + 0x30 * n] == 0xc0c0);
        }
        must(e->r[0x160fc] == 0xc0000 && e->r[0x1612c] == 0xc0000 && e->r[0x16130] == 0xc && e->r[0x160e4] == 2 && e->r[0x4f004] == 3 && e->r[0x160f4] == 1u << interface && e->r[0x16110] == 1u << interface);
        must(e->r[I] == 1 && e->r[I + 0x25c] == 0xf0002 && e->r[I + 4] == 0 && e->r[I + 0x60] == 0x101 && !e->r[I + 0x2c] && !e->r[I + 0x34] && !e->r[I + 0x40] && e->r[I + 0x3c] == e->r[I + 0x64]);   // as the panel's
        // The timing: the interface counts pairs of pixels.
        const unsigned line = e->r[I + 8] >> 16;
        must(line == m.hTotal / 2u && e->r[I + 0xc] == line * m.vTotal && e->r[I + 0x3c] >> 16 == line - 1 && (e->r[I + 0x3c] >> 16) - (e->r[I + 0x3c] & 0xffff) + 1 == half);
        must((e->r[I + 0x24] + 1 - e->r[I + 0x1c]) == line * m.height - (e->r[I + 0x3c] & 0xffff) && e->r[I + 0x50] == 2);
        must((e->v[0xb8] & 0xffff) == 0x2020 && (e->v[0xbc] & 0xff) == 0x20 && e->v[0x200] == 0xecff);
        ++modes;
        // A picture, and the pointer: at an edge only the part inside is fetched, and from its own place in the glyph.
        e->vsync();
        p.flip(at + 0x2000000);
        must(p.pending(p.pictureBits) && e->r[0x8014] == at + 0x2000000 && e->r[0xa014] == e->r[0x8014]);
        struct { int x, y; bool shown; unsigned size, from, to; } spots[] = {
            {100, 200, true, 40u << 16 | 24, 0, 200u << 16 | 100}, {-10, -5, true, 35u << 16 | 14, 5u << 16 | 10, 0}, {int(half) - 12, 50, true, 40u << 16 | 24, 0, 50u << 16 | (half - 12)},
            {m.width - 4, m.height - 7, true, 7u << 16 | 4, 0, unsigned(m.height - 7) << 16 | unsigned(m.width - 4)}, {m.width, 10, false, 0, 0, 0}, {5, -40, false, 0, 0, 0}, {0, 0, true, 40u << 16 | 24, 0, 0}};
        for (const auto &s : spots) {
            const unsigned was = e->r[0x16018];
            p.place(true, s.x, s.y, 24, 40, 0xe0000000);
            must((e->r[0x16018] & was) == was && p.pointing == s.shown && e->r[0x160fc] == (0xc0000u | (s.shown ? 4 : 0)) && e->r[0x1612c] == e->r[0x160fc]);
            for (const unsigned l : {0x46000u, 0x47000u}) must(e->r[l + 0x74] == (s.shown ? 0xc002u : 0xc0c0u));
            if (s.shown) must(e->r[0x28000] == s.size && e->r[0x28008] == s.from && e->r[0x28010] == s.to && e->r[0x28030] == 0x237ff && e->r[0x28014] == 0xe0000000);
            ++places;
        }
        p.place(false, 0, 0, 24, 40, 0xe0000000);
        must(!p.pointing);
        // Black and back, and the end: nothing is fetched when the interface stands, and the next one finds it free.
        p.blacken(true);
        must(e->r[0x160fc] == 0 && e->r[0x46044] == 0xc0c0);
        p.place(true, 10, 10, 24, 40, 0xe0000000);
        must(!p.pointing && e->r[0x160fc] == 0);
        p.blacken(false);
        must(e->r[0x160fc] == 0xc0000 && e->r[0x46044] == 0x4342);
        p.end();
        must(!p.runs && p.free() && !e->r[I] && !e->r[0x4f004] && !e->r[0x160f4]);
        for (const auto &[a, x] : before) if (!Engine::ours(a)) must(e->r[a] == x);
        must(!p.begin(m, interface, at, row));
    }
    // Refused, with nothing written.
    unsigned refused = 0;
    auto no = [&](int why, auto change, ScreenMode m = mode(1920, 1080, 2200, 1125, 148500), unsigned row = 7680) {
        auto e = std::make_unique<Engine>();
        change(*e);
        must(e->pipe.begin(m, 4, 0xe0020000, row) == why && !e->writes && !e->pipe.runs);
        ++refused;
    };
    no(-1, [](Engine &e) { e.r[0x150fc] |= 1u << 18; });
    no(-1, [](Engine &e) { e.r[0x1512c] |= 4; });
    no(-1, [](Engine &e) { e.r[0x160f4] = 1; });
    no(-1, [](Engine &e) { e.r[0x38000] = 1; });
    no(-2, [](Engine &e) { e.r[0x4030] = 0x2342ff; });
    no(-4, [](Engine &) {}, mode(1922, 1080, 2200, 1125, 148500), 7744);
    no(-4, [](Engine &) {}, mode(1920, 1080, 2200, 1125, 148500), 7000);
    no(-4, [](Engine &) {}, mode(5760, 1080, 6000, 1125, 148500), 23040);
    printf("screen: %u modes, %u places of the pointer, %u refusals\n", modes, places, refused);
}
