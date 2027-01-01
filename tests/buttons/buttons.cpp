// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/buttons/Buttons.h: what the chips' registers mean, a finger on a button, a bus that fails, and what the system is told.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>
#include "../../drivers/buttons/Buttons.h"
#include "../../drivers/buttons/WakeKey.h"
#include "../../platform/PmicRead.h"
using namespace surface6;

struct Chips {                              // the arbiter with the three pages and others around them
    unsigned regs[0x40000 / 4] = {}, commands = 0;
    unsigned char page[3][256] = {};        // power, left, right
    bool silent = false;
    unsigned core(unsigned at) const { return !at ? 0x80000002 : at == 4 ? 40 : at == 8 ? 5 : 0; }      // two buses
    unsigned map(unsigned at) const
    {
        const unsigned n = at / 4;          // the right button's page on the first bus is another chip's, and the left one's on the second
        return n == 7 ? 0x13 : n == 21 ? 0x18d : n == 22 ? 0xb8c : n == 30 ? 0x113 : n == 42 ? 0x18d : n == 43 ? 0xb8c : 0x200 + n;
    }
    unsigned channel(unsigned at) const { return regs[at / 4]; }
    void channel(unsigned at, unsigned v)
    {
        const unsigned c = at / 0x20, n = c == 7 ? 0 : c == 21 ? 1 : 2;
        assert(!(at & 0x1f) && v >> 27 == 1 && (v & 0x7fff00f) == 7 && (c == 7 || c == 21 || c == 43));     // reads only, of these three alone
        ++commands;
        regs[at / 4 + 2] = !silent;
        if (!silent) __builtin_memcpy(&regs[at / 4 + 6], page[n] + (v >> 4 & 0xff), 8);
    }
    void pause(unsigned) {}
};

static ButtonPages examined(PmicRead<Chips, 3> &chips)
{
    uint32_t block[2], how[2];
    ButtonPages p;
    assert(!chips.read(ButtonPages::power, ButtonPages::kind, block));
    p.examine(block);
    for (unsigned side = 0; side < 2; ++side) {
        assert(!chips.read(chips.pages[1 + side], ButtonPages::kind, block) && !chips.read(chips.pages[1 + side], ButtonPages::mode, how));
        p.examine(side, block, how);
    }
    return p;
}

int main()
{
    static Chips bus;
    PmicRead<Chips, 3> chips(bus);
    chips.pages[0] = ButtonPages::power;
    chips.pages[1] = ButtonPages::left;
    chips.pages[2] = ButtonPages::right;
    assert(!chips.survey() && chips.channel[0] == 7 && chips.channel[1] == 21 && chips.channel[2] == 43);
    auto *power = bus.page[0], *left = bus.page[1], *right = bus.page[2];
    const auto pin = [](unsigned char *r) { r[4] = 0x10; r[5] = 0x13; r[0x40] = 0; r[0x42] = 0; r[0x46] = 0x80; r[0x10] = 1; };
    power[4] = 1; power[5] = 9;
    pin(left); pin(right);
    auto p = examined(chips);
    assert(p.usable && p.pins[0].usable && p.pins[1].usable && p.powerKind == 0x901 && p.pins[0].kind == 0x1310 && p.pins[0].mode == 0x8000);
    // [measured, 27.3-0.2.0] Bit 4 stands by itself, and nothing comes with the right button, bit 6 included.
    assert(!p.pressed(0x10, 1, 1) && !p.pressed(0x40, 1, 1) && p.pressed(0x80, 1, 1) == PowerButton && p.pressed(0x10, 0, 1) == LeftButton && p.pressed(0x10, 1, 0) == RightButton &&
           p.pressed(0xff, 0, 0) == 7 && !p.pressed(0x7f, 0xff, 0xff));
    {   // Every page of both buses, those of the second told apart from those of the first.
        unsigned pages = 0, twin = 0;
        chips.each([&](unsigned page, unsigned at) { assert(at == pages++ && page >> 13 == (at >= 40)); if (page == (0x18d | chips.bus)) twin = at; });
        assert(pages == 45 && twin == 42);
    }
    // An output, a pin that is off, something else than a pin: no button, and the others stay. The older layout of the mode.
    right[0x40] = 1; p = examined(chips); assert(!p.pins[1].usable && p.pressed(0x10, 0, 0) == LeftButton); right[0x40] = 0;
    left[0x40] = 1; p = examined(chips); assert(!p.pins[0].usable && !p.pins[1].usable && p.pressed(0x80, 0, 0) == PowerButton);
    left[0x40] = 2; assert(examined(chips).pins[0].usable);
    left[0x46] = 0; assert(!examined(chips).pins[0].usable);
    left[0x46] = 0x80; left[4] = 0x11; assert(!examined(chips).pins[0].usable);
    left[4] = 0x10; left[5] = 9; left[0x40] = 0x21; assert(examined(chips).pins[0].usable);
    left[0x40] = 0x11; assert(!examined(chips).pins[0].usable);
    pin(left);
    right[0x42] = 4; assert(!examined(chips).pins[1].usable && examined(chips).pins[0].usable); right[0x42] = 0;       // another pull: no button
    power[5] = 4; p = examined(chips); assert(!p.usable && !p.pressed(0xff, 1, 1));
    const unsigned asked = bus.commands;
    bus.silent = true;
    uint32_t w[2];
    assert(chips.read(ButtonPages::left, ButtonPages::state, w) == chips.Busy && bus.commands == asked + 1 && !w[0]);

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
        const auto seen = play({{2000 + shift, LeftButton}, {2100 + shift, 0}, {2300, uint8_t(RightButton | PowerButton)}, {2900, 0}}, 4000, b);
        assert(seen.size() == 4 && seen[0].second == LeftButton && !seen[1].second && seen[2].second == (RightButton | PowerButton) && !seen[3].second);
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
        const auto seen = play({{0, RightButton}, {5000, 0}, {6000, RightButton}, {6200, 0}}, 7000, b);
        assert(seen.size() == 2 && seen[0].first >= 6000 && b.presses[1] == 1);
        Buttons stuck;
        assert(play({{0, LeftButton}}, 20000, stuck).empty() && !stuck.presses[0] && stuck.rest(20000) == Buttons::idleMs);
    }
    {   // The bus fails while a button is held: it is let go, and is not pressed again by the end of the fault alone... unless a finger is still there.
        Buttons b;
        const auto seen = play({{2000, 1}, {2300, 1, false}, {2600, 0}}, 3000, b);
        assert(seen.size() == 2 && !seen[1].second && seen[1].first < 2400 && b.presses[0] == 1);
        Buttons dead;
        assert(play({{0, 7, false}, {3000, 7}}, 5000, dead).empty());       // no answer is no release
    }
    // Held another way: the button farther right or higher up is the louder one. A button that is held keeps its meaning.
    {
        VolumeSides sides;
        unsigned degrees = 0, looks = 0;
        const auto turned = [&] { ++looks; return degrees; };
        for (degrees = 0; degrees < 360; degrees += 90) {
            const bool other = degrees == 180 || degrees == 270;    // left is louder in landscape, the upper one in portrait
            assert(sides.look(LeftButton, turned) == (other ? RightButton : LeftButton) && sides.look(LeftButton | PowerButton, turned) == ((other ? RightButton : LeftButton) | PowerButton));
            assert(sides.look(VolumeSides::both, turned) == VolumeSides::both && !sides.look(0, turned) && sides.look(RightButton, turned) == (other ? LeftButton : RightButton) && sides.look(PowerButton, turned) == PowerButton);
        }
        assert(looks == 8);
        degrees = 180;
        assert(sides.look(LeftButton, turned) == RightButton);
        degrees = 0;
        assert(sides.look(LeftButton, turned) == RightButton && sides.look(VolumeSides::both, turned) == VolumeSides::both && sides.look(RightButton, turned) == LeftButton);
        assert(!sides.look(0, turned) && sides.look(RightButton, turned) == RightButton && looks == 10);
    }
    for (unsigned h = 0; h < 8; ++h) assert(buttonsReport(uint8_t(h)) == (h & 3));
    {   // The power button and a finger. Every ten milliseconds a look, as the driver does while something moves.
        using P = PowerPress;
        P p;
        unsigned t = 1000, taps = 7;
        bool dark = false, may = true;
        const auto go = [&](bool held, unsigned ms) {
            std::vector<P::Act> acts;
            for (unsigned end = t + ms; t < end; t += 10) if (const auto a = p.look(held, dark, taps, may, t)) acts.push_back(a);
            return acts;
        };
        const std::vector<P::Act> none, light = {P::Light}, sleep = {P::Sleep};
        assert(go(true, 300) == none && go(false, 1000) == none);               // held when it all began
        assert(go(true, 200) == none && go(false, 100) == sleep);               // a short press, when it ends
        assert(go(true, 3000) == none && go(false, 100) == none);               // a long one is the power chip's
        may = false;
        assert(go(true, 200) == none && go(false, 100) == none);                // sleep is switched off
        dark = true;
        assert(go(false, 2000) == none);
        assert(go(true, 200) == light && go(false, 100) == none);               // light at once, and once; still dark
        ++taps;
        assert(go(false, 500) == light);
        dark = false;
        ++taps;
        assert(go(false, 500) == none);                                         // a finger on the lit display is nobody's here
        may = true;
        dark = true;
        assert(go(false, 300) == none);
        ++taps;                                                                 // it was on the display while that went out
        assert(go(false, 1000) == none);
        assert(go(true, 100) == light);
        dark = false;                                                           // lit while the button is still down: that press is used up
        assert(go(true, 300) == none && go(false, 1000) == none && go(true, 100) == none && go(false, 100) == sleep);
        // The press that woke the machine does not send it to sleep again, and fingers meanwhile do not count.
        p.afterSleep();
        taps += 3;
        assert(go(true, 400) == none && go(false, 1000) == none && go(true, 100) == none && go(false, 50) == sleep);
        assert(p.lights == 3 && p.sleeps == 3);
        // The clock's turn.
        p = P{};
        t = ~0u - 105;
        const unsigned end = 60;
        bool slept = false;
        for (unsigned i = 0; i < 30; ++i, t += 10) slept |= p.look(i > 2 && t > end, false, 0, true, t) == P::Sleep;
        assert(slept);
    }
    // The descriptor: a report of eight bits, and which usages it has.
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
    assert((usages(buttonsDescriptor, sizeof(buttonsDescriptor)) == std::vector<unsigned>{1, 0xe9, 0xea, 0x30}));  // left: louder, right: quieter
    {   // Asleep: a look every 50 ms, of a clock with 19.2 MHz that has run for long.
        constexpr uint64_t hz = 19200000, step = hz / 20;
        for (const uint64_t start : {uint64_t(0), uint64_t(1) << 40}) {
            WakeKey k;
            uint64_t t = start;
            const auto look = [&](bool answered, bool pressed) { t += step; return k.look(answered, pressed, t, hz); };
            for (unsigned i = 0; i < 100; ++i) assert(look(true, true) == WakeKey::Stay);           // the press that sent it to sleep, held for five seconds
            for (unsigned i = 0; i < 1000; ++i) assert(look(true, false) == WakeKey::Stay);
            assert(k.sleeps == 1 && look(true, true) == WakeKey::Wake);                             // one look is enough
            // The next sleep begins anew, and one after hours too.
            for (const uint64_t gap : {2 * hz, 40000 * hz}) {
                t += gap;
                const unsigned before = k.sleeps;
                assert(look(true, true) == WakeKey::Stay && look(true, true) == WakeKey::Stay && look(true, false) == WakeKey::Stay);
                assert(look(true, true) == WakeKey::Wake && k.sleeps == before + 1);
            }
            // A chip that does not answer: some misses do not matter, two seconds of them wake the machine.
            t += 5 * hz;
            assert(look(true, false) == WakeKey::Stay);
            for (unsigned i = 0; i < 39; ++i) assert(look(false, true) == WakeKey::Stay);
            assert(look(true, false) == WakeKey::Stay);
            for (unsigned i = 0; i < 39; ++i) assert(look(false, false) == WakeKey::Stay);
            assert(look(false, false) == WakeKey::Deaf);
        }
    }
    {   // The press that woke the machine is not told, the next one is.
        Buttons b;
        unsigned t = 0;
        const auto go = [&](uint8_t now, unsigned ms) { uint8_t held = 0; for (unsigned end = t + ms; t < end; t += 10) held |= b.look(now, true, t); return held; };
        go(0, 100);
        assert(go(PowerButton, 100) == PowerButton && b.held == PowerButton);           // asleep before it is let go of
        t += 5000;
        b.afterSleep();
        assert(!go(PowerButton, 800) && !go(0, 100) && go(PowerButton, 100) == PowerButton && b.presses[2] == 2);
    }
    puts("PASS the buttons: only read, one press for a press, no other pin ever counts, nothing stuck, the power button wakes and does not send to sleep again");
}
