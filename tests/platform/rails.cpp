// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// platform/RailLook.h on a model of the arbiter: read commands only, a word on the disk before each chip, and nobody else's pages.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "../../platform/RailLook.h"
#include "../../drivers/buttons/Buttons.h"
using namespace surface6;

struct Bus {
    std::vector<unsigned> regs = std::vector<unsigned>(0x40000 / 4), table[2];
    unsigned commands = 0, notes = 0, refuse = 0, stopAt = ~0u;
    bool silent = false, full = false;
    std::string word;
    unsigned core(unsigned at) const { return !at ? 0x80050000 : at == 4 ? unsigned(table[0].size()) : at == 8 ? unsigned(table[1].size()) : 0; }
    unsigned map(unsigned at) const { const unsigned i = at / 4; return i < table[0].size() ? table[0][i] : table[1].at(i - table[0].size()); }
    unsigned channel(unsigned at) const { return regs.at(at / 4); }
    void channel(unsigned at, unsigned v)
    {
        assert(!(at & 0x1f) && v >> 27 == 1 && (v & 7) == 7);                  // the read command, and no other place
        const unsigned i = at / 0x20, page = map(4 * i) + (i < table[0].size() ? 0 : 0x2000), from = v >> 4 & 0xff;
        ++commands;
        assert(page != ButtonPages::power && page != ButtonPages::left && page != ButtonPages::right && !(page >= 0x70 && page < 0x80));
        assert(word == std::string("chip ") + char('0' + page / 0x2000) + char("0123456789abcdefghijklmnopqrstuv"[page % 0x2000 / 256]));      // on the disk already
        assert(from == 0 || from == 8 || from == 0x40);
        if (silent) return;
        regs[at / 4 + 2] = page == refuse ? 1 | 1 << 5 : 1;
        uint8_t b[8] = {};
        const unsigned block = page & 0xff;
        if (from == 0) { b[4] = full || block >= 0xc0 ? 0x04 : block >= 0x9b ? 0x03 : 0x10; b[5] = uint8_t(block); }
        if (from == 8) b[0] = block & 1 ? 0x80 : 0;
        if (from == 0x40) { b[0] = 0x08; b[1] = 0x07; b[5] = 7; b[6] = block & 1 ? 0x80 : 0; }
        memcpy(&regs[at / 4 + 6], b, 8);
    }
    void pause(unsigned) {}
    bool note(const char *w) { assert(strlen(w) <= 8); if (notes == stopAt) return false; ++notes; word = w; return true; }
};
int main()
{
    using Look = RailLook<Bus>;
    static Look look;
    static char text[Look::room];
    const auto fill = [](Bus &b) {
        for (const unsigned chip : {0u, 1u, 5u}) for (const unsigned block : {0x13u, 0x70u, 0x8du, 0x9bu, 0xc1u, 0xc2u}) b.table[0].push_back(chip << 8 | block);
        for (const unsigned block : {0x8cu, 0xc1u}) b.table[1].push_back(0xb00 | block);
    };
    { Bus b; fill(b); assert(!look.run(b) && look.count == 10 && look.pages == 20 - 4 && b.notes == 5 && b.word == "fine");
      assert(b.commands == look.pages + 2 * look.count); look.took = 7;
      const unsigned n = look.say(snprintf, text, sizeof(text));
      assert(n == strlen(text) && strstr(text, "v=1 why=0 supplies=10 pages=16 refused=0 silent=0 us=7\n0 009b 039b 80000000 0807000000078000\n") && strstr(text, "\n1 0bc1 04c1 80000000 0807000000078000\n")); }
    { Bus b; fill(b); b.refuse = 0x1c1; assert(!look.run(b) && look.count == 9 && look.refused == 1); }
    { Bus b; fill(b); b.silent = true; assert(look.run(b) == Look::Chips::Busy && look.silent == 9 && !look.count && b.word != "fine"); }
    { Bus b; fill(b); b.stopAt = 2; assert(look.run(b) == Look::NoNote && look.count == 6); }
    { Bus b; b.full = true; for (unsigned i = 0; i < 300; ++i) b.table[0].push_back(0x200 + i); assert(look.run(b) == Look::Full && look.count == Look::most);
      look.took = 4294967295u; assert(look.say(snprintf, text, sizeof(text)) < sizeof(text) && text[strlen(text) - 1] == '\n'); }
    puts("rails: ok");
}
