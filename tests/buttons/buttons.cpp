// SPDX-License-Identifier: MIT
// drivers/buttons/Buttons.h: what the chips' registers mean, a finger on a button, a bus that fails, and what the system is told.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>
#include "../../drivers/buttons/Buttons.h"
#include "../../platform/PmicRead.h"
using namespace surface6;

struct Chips {                              // the arbiter with both pages and others around them
    unsigned regs[0x40000 / 4] = {}, commands = 0;
    unsigned char power[256] = {}, up[256] = {};
    bool silent = false;
    unsigned core(unsigned at) const { return at ? 40 : 0x80000002; }
    unsigned map(unsigned at) const { return at / 4 == 7 ? 0x13 : at / 4 == 21 ? 0x18d : at / 4 == 22 ? 0x8d : at / 4 == 30 ? 0x113 : 0x200 + at / 4; }
    unsigned channel(unsigned at) const { return regs[at / 4]; }
    void channel(unsigned at, unsigned v)
    {
        const unsigned c = at / 0x20;
        assert(!(at & 0x1f) && v >> 27 == 1 && (v & 0x7fff00f) == 7 && (c == 7 || c == 21));       // reads only, of these two alone
        ++commands;
        regs[at / 4 + 2] = !silent;
        if (!silent) __builtin_memcpy(&regs[at / 4 + 6], (c == 7 ? power : up) + (v >> 4 & 0xff), 8);
    }
    void pause(unsigned) {}
};

static ButtonPages examined(Chips &bus, PmicRead<Chips, 2> &chips)
{
    uint32_t a[2], b[2], c[2];
    assert(!chips.read(ButtonPages::power, ButtonPages::kind, a) && !chips.read(ButtonPages::up, ButtonPages::kind, b) && !chips.read(ButtonPages::up, ButtonPages::mode, c));
    ButtonPages p;
    p.examine(a, b, c);
    (void)bus;
    return p;
}

int main()
{
    static Chips bus;
    PmicRead<Chips, 2> chips(bus);
    chips.pages[0] = ButtonPages::power;
    chips.pages[1] = ButtonPages::up;
    assert(!chips.survey() && chips.channel[0] == 7 && chips.channel[1] == 21);
    bus.power[4] = 1; bus.power[5] = 9;
    bus.up[4] = 0x10; bus.up[5] = 0x10; bus.up[0x40] = 0; bus.up[0x46] = 0x80; bus.up[0x10] = 1;
    auto p = examined(bus, chips);
    assert(p.usable && p.upUsable && p.powerKind == 0x901 && p.upKind == 0x1010 && p.upMode == 0x8000);
    assert(!p.pressed(0, 1) && p.pressed(0x40, 1) == VolumeDown && p.pressed(0x80, 1) == PowerButton && p.pressed(0, 0) == VolumeUp && p.pressed(0xff, 0) == 7 && !p.pressed(0x3f, 0xff));
    // An output, a pin that is off, something else than a pin: no volume up, and the others stay. The older layout of the mode.
    bus.up[0x40] = 1; p = examined(bus, chips); assert(!p.upUsable && p.pressed(0x40, 0) == VolumeDown);
    bus.up[0x40] = 2; assert(examined(bus, chips).upUsable);
    bus.up[0x46] = 0; assert(!examined(bus, chips).upUsable);
    bus.up[0x46] = 0x80; bus.up[4] = 0x11; assert(!examined(bus, chips).upUsable);
    bus.up[4] = 0x10; bus.up[5] = 9; bus.up[0x40] = 0x21; assert(examined(bus, chips).upUsable);
    bus.up[0x40] = 0x11; assert(!examined(bus, chips).upUsable);
    bus.power[5] = 4; p = examined(bus, chips); assert(!p.usable && !p.pressed(0xff, 1));
    const unsigned asked = bus.commands;
    bus.silent = true;
    uint32_t w[2];
    assert(chips.read(ButtonPages::up, ButtonPages::state, w) == chips.Busy && bus.commands == asked + 1 && !w[0]);

    // Fingers. TIMES: from when on which buttons are down; every change the system sees comes out.
    struct Step { unsigned at; uint8_t down; bool valid = true; };
    auto play = [](std::vector<Step> steps, unsigned end, Buttons &b, unsigned from = 1000) {
        std::vector<std::pair<unsigned, uint8_t>> seen;
        uint8_t last = 0;
        for (unsigned ms = from; ms < end;) {
            Step s{0, 0};
            for (auto &x : steps) if (x.at <= ms) s = x;
            const uint8_t held = b.look(s.down, s.valid, ms);
            if (held != last) seen.push_back({ms, held});
            last = held;
            const unsigned rest = b.rest(ms);
            assert(rest == Buttons::quickMs || rest == Buttons::idleMs);
            ms += rest;
        }
        return seen;
    };
    for (unsigned shift = 0; shift < 40; ++shift) {      // wherever the press falls between two looks
        Buttons b;
        const auto seen = play({{2000 + shift, VolumeUp}, {2100 + shift, 0}, {2300, uint8_t(VolumeDown | PowerButton)}, {2900, 0}}, 4000, b);
        assert(seen.size() == 4 && seen[0].second == VolumeUp && !seen[1].second && seen[2].second == (VolumeDown | PowerButton) && !seen[3].second);
        assert(seen[0].first - 2000 - shift <= Buttons::idleMs + Buttons::settleMs + Buttons::quickMs && seen[1].first - 2100 - shift <= 40);
        assert(b.presses[0] == 1 && b.presses[1] == 1 && b.presses[2] == 1);
    }
    {   // A contact that bounces is one press.
        Buttons b;
        const auto seen = play({{2000, 1}, {2012, 0}, {2024, 1}, {2036, 0}, {2048, 1}, {2500, 0}, {2512, 1}, {2524, 0}}, 3000, b);
        assert(seen.size() == 2 && b.presses[0] == 1);
    }
    {   // Held while the system starts, or a line that is always low: nothing, until it was released. No quick looks for it either.
        Buttons b;
        const auto seen = play({{0, VolumeDown}, {5000, 0}, {6000, VolumeDown}, {6200, 0}}, 7000, b);
        assert(seen.size() == 2 && seen[0].first >= 6000 && b.presses[1] == 1);
        Buttons stuck;
        assert(play({{0, VolumeUp}}, 20000, stuck).empty() && !stuck.presses[0] && stuck.rest(20000) == Buttons::idleMs);
    }
    {   // The bus fails while a button is held: it is let go, and is not pressed again by the end of the fault alone... unless a finger is still there.
        Buttons b;
        const auto seen = play({{2000, 1}, {2300, 1, false}, {2600, 0}}, 3000, b);
        assert(seen.size() == 2 && !seen[1].second && seen[1].first < 2400 && b.presses[0] == 1);
        Buttons dead;
        assert(play({{0, 7, false}, {3000, 7}}, 5000, dead).empty());       // no answer is no release
    }
    // What the system gets: never the power button while it is not given.
    assert(!powerButtonGiven);
    for (unsigned h = 0; h < 8; ++h) assert(buttonsReport(uint8_t(h), false) == (h & 3) && buttonsReport(uint8_t(h), true) == h);
    // Both descriptors: a report of eight bits, and which usages it has.
    auto usages = [](const uint8_t *d, unsigned n) {
        std::vector<unsigned> found;
        unsigned size = 0, count = 0, bits = 0, depth = 0;
        for (unsigned i = 0; i < n; i += 1 + (d[i] & 3)) {
            const unsigned v = d[i] & 3 ? d[i + 1] : 0;
            switch (d[i] & 0xfc) {
            case 0x08: found.push_back(v); break;
            case 0x74: size = v; break;
            case 0x94: count = v; break;
            case 0x80: bits += size * count; break;
            case 0xa0: ++depth; break;
            case 0xc0: --depth; break;
            }
        }
        assert(bits == 8 && !depth);
        return found;
    };
    assert((usages(buttonsDescriptor, sizeof(buttonsDescriptor)) == std::vector<unsigned>{1, 0xe9, 0xea}));
    assert((usages(buttonsDescriptorWithPower, sizeof(buttonsDescriptorWithPower)) == std::vector<unsigned>{1, 0xe9, 0xea, 0x30}));
    puts("PASS the buttons: only read, one press for a press, nothing stuck, the power button counted and kept back");
}
