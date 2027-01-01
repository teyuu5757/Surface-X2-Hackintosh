// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A display on a USB-C port is asked what it is (drivers/usb4/Screen.h, and screen() in Usb4Trial.h), on a model of the X2's controllers, of the PHY's
// part for them and of a display that answers by the rules of the standard. As strict as the machine: a register in a hole, without its clock or in its
// reset ends the test, and so does, while only that is asked, every write to the picture's own link. Then the link itself and the desktop on it
// (ScreenLink.h, desktop() in Usb4Trial.h): what is known to restart this machine ends the test there, above all a clock whose PHY is gone.
#include "Machine.h"

struct Display {
    std::map<uint32_t, uint8_t> dpcd;
    uint8_t edid[256]{};
    unsigned pointer = 0, asked = 0, defers = 0, sleeps = 0;
    bool silent = false, deaf = false;                                          // DEAF: no description
    unsigned needs = 1, slowest = 0, trainings = 0, lanesLeft = 4;              // the strength at which it hears, and the fastest rate that works (0: any)
    bool linked = false, segment = false;                                       // SEGMENT: a repeater before it that takes part
    void trained(uint32_t at, uint8_t v, bool begins)
    {
        // 0x102: a pattern. The lanes are heard once they are strong enough.
        const uint32_t base = at == 0x102 ? 0x202 : at + 0x20;
        const unsigned strength = dpcd[at + 1] & 3, lanes = dpcd[0x101] & 31;
        const bool good = strength >= needs && (!slowest || dpcd[0x100] <= slowest) && lanes <= lanesLeft && (!segment || at != 0x102 || repeater);
        const uint8_t each = !good ? 0 : (v & 15) == 1 ? 1 : 7;
        for (unsigned k = 0; k < 3; ++k) dpcd[base + k] = 0;
        for (unsigned k = 0; k < lanes; ++k) dpcd[base + k / 2] |= each << 4 * (k % 2);
        if (each == 7) dpcd[base + 2] = 1;
        const uint8_t wish = needs | needs << 4;
        dpcd[at == 0x102 ? 0x206 : at + 0x23] = dpcd[at == 0x102 ? 0x207 : at + 0x24] = wish;
        if (at != 0x102 && each == 7) repeater = true;
        if (begins && at == 0x102 && (v & 15) == 1) ++trainings;
        if (at == 0x102 && !v) { linked = dpcd[0x204] == 1 && (dpcd[0x202] & 7) == 7; if (linked) { dpcd[0x202] = lanes > 1 ? 0x77 : 7; dpcd[0x203] = lanes > 2 ? 0x77 : 0; } }
    }
    bool repeater = false;
    Display()
    {
        const uint8_t caps[16] = {0x12, 0x14, 0xc4, 0x01, 0x01, 0x15, 0x01, 0x01, 0x02, 0x00, 0x04};
        for (unsigned i = 0; i < 16; ++i) dpcd[i] = caps[i];
        dpcd[0x500] = 0x00; dpcd[0x501] = 0x1c; dpcd[0x502] = 0xf8;
        dpcd[0x600] = 2;
        describe(edid, 1);
        cta(edid + 128);
    }
    static void whole(uint8_t *d) { unsigned s = 0; for (unsigned i = 0; i < 127; ++i) s += d[i]; d[127] = uint8_t(0 - s); }
    // 3840x2160 at 60 Hz (533.25 MHz, the timing of CTA-861's reduced blanking), and a serial number that nobody may be shown.
    static void describe(uint8_t *d, unsigned extensions)
    {
        static const uint8_t head[] = {0, 255, 255, 255, 255, 255, 255, 0, 0x4c, 0x2d, 0x34, 0x12, 0x78, 0x56, 0x34, 0x12, 10, 34, 1, 4, 0xb5, 60, 34, 0x78, 0x3a};
        memcpy(d, head, sizeof(head));
        static const uint8_t timing[18] = {0x4d, 0xd0, 0x00, 0xa0, 0xf0, 0x70, 0x3e, 0x80, 0x30, 0x20, 0x35, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1a};
        memcpy(d + 54, timing, 18);
        static const uint8_t name[18] = {0, 0, 0, 0xfc, 0, 'T', 'E', 'S', 'T', ' ', 'S', 'C', 'R', 'E', 'E', 'N', '\n', ' '};
        memcpy(d + 72, name, 18);
        static const uint8_t serial[18] = {0, 0, 0, 0xff, 0, 'S', 'E', 'C', 'R', 'E', 'T', '9', '9', '\n', ' ', ' ', ' ', ' '};
        memcpy(d + 90, serial, 18);
        d[126] = uint8_t(extensions);
        whole(d);
    }
    void three() { uint8_t *d = edid + 128; d[4] = 0x43; d[2] = 4 + 4; d[5] = 16; d[6] = 95; d[7] = 97; whole(d); }         // and 2160p30
    static void cta(uint8_t *d) { d[0] = 2; d[1] = 3; d[2] = 4 + 3; d[4] = 0x42; d[5] = 16; d[6] = 97; whole(d); }     // 1080p60 and 2160p60
};

// The two controllers with what is around them.
struct Controllers {
    Machine &m;
    Display *display[2]{};
    std::map<uint32_t, uint32_t> clocks = {{displayBus, 1}, {0x8064, 1u << 31}, {0x8080, 1u << 31}}, own;
    std::vector<uint8_t> fifo[2];
    std::vector<uint8_t> out[2];
    size_t next[2]{};
    bool reading[2]{}, stuck = false, mute = false, held = false, may = false, dumb = false;       // MAY: the picture's link, too
    unsigned writes = 0, sent = 0;
    bool engine = false;                                                        // the display engine gives pictures to the interface
    explicit Controllers(Machine &machine) : m(machine) { own[0] = own[0x8000] = 0x10020003; }

    uint32_t clockGet(uint32_t at) { known(at); return clocks[at]; }
    void known(uint32_t at) const
    {
        const bool aux = at == displayBus || at == 0x8064 || at == 0x8080 || at == 0x8234 || at == 0x8238 || at == 0x8298 || at == 0x829c;
        bool link = false;
        for (const LinkClocks &c : linkClocks)
            link |= at == c.link || at == c.half || at == c.pixel || at == c.linkRoot || at == c.linkRoot + 4 || at == c.linkRoot + 0x18 || (at >= c.pixelRoot && at <= c.pixelRoot + 0x10 && !(at & 3));
        must(aux || (may && link));
    }
    // Whether the PHY of port I makes the link's clock now.
    bool phyRuns(unsigned i) { auto &p = m.chip[i].phy; return p[0x2118] == 0x20 && (p[0x2410] == 0x19 || p[0x2410] == 9) && (p[0x2418] & 0x61) == 0x61 && (p[0x2418] & 0x18) && p[0x2474] == 0x3e && p[0x2414] == 0x2f; }
    bool on(uint32_t at) const { const auto c = clocks.find(at); return c != clocks.end() && c->second & 1 && !(c->second >> 31); }
    // A root whose source stands still never answers, and a branch behind it stands.
    bool feeds(unsigned i, uint32_t rootAt, unsigned from) { const unsigned s = clocks[rootAt + 4] >> 8 & 7; must(!s || s == from); return !s || phyRuns(i); }
    // After every change of the PHY: no clock may run whose source has gone.
    void check() { for (unsigned i = 0; i < 2; ++i) if (on(linkClocks[i].link) || on(linkClocks[i].pixel)) must(phyRuns(i)); }
    void clockSet(uint32_t at, uint32_t v)
    {
        known(at);
        ++writes;
        must(at != displayBus);
        for (unsigned i = 0; i < 2; ++i) {
            const LinkClocks &c = linkClocks[i];
            if (at == c.linkRoot || at == c.pixelRoot) {
                const bool pixels = at == c.pixelRoot;
                // It is changed only while nothing hangs on it, or while both sources run.
                clocks[at] = feeds(i, at, pixels ? c.pixelFrom : c.linkFrom) && !stuck ? v & ~1u : v;
                if (pixels && clocks[at + 4] >> 8 & 7) must((clocks[at + 4] >> 12 & 3) == 2 && clocks[at + 8] && clocks[at + 0xc] && clocks[at + 0x10]);
                return;
            }
            if (at == c.link || at == c.half || at == c.pixel) {
                const bool pixels = at == c.pixel;
                const uint32_t rootAt = pixels ? c.pixelRoot : c.linkRoot;
                if (v & 1) must(clocks[rootAt + 4] >> 8 & 7);
                if (!(v & 1) && pixels) must(!engine);
                clocks[at] = (v & 0x7fffffff) | (v & 1 && !stuck && feeds(i, rootAt, pixels ? c.pixelFrom : c.linkFrom) ? 0 : 1u << 31);
                return;
            }
            if (at == c.linkRoot + 0x18) must(false);
        }
        if (at == 0x8234 || at == 0x8298) { clocks[at] = stuck ? v : v & ~1u; return; }
        if (at == 0x8064 || at == 0x8080) { must(!(clocks[at + (at == 0x8064 ? 0x1d4 : 0x21c)] & 0x700)); v = (v & 0x7fffffff) | (v & 1 && !stuck ? 0 : 1u << 31); }
        clocks[at] = v;
    }
    unsigned which(uint32_t at)
    {
        const uint32_t o = at & 0x7fff;
        must(at < 0x10000 && !(at & 3));
        const unsigned i = at >> 15;
        if (o >= 0x400) must(may && ((o >= 0x1000 && o < 0x1c00 && on(linkClocks[i].link) && phyRuns(i)) || (o >= 0x2000 && o < 0x2400 && on(linkClocks[i].pixel) && phyRuns(i))));
        return i;
    }
    bool fixed[2]{};                                            // it has sent a picture, and says so until its reset
    void clocked(unsigned i) const { const uint32_t c = clocks.at(i ? 0x8080 : 0x8064); must(c & 1 && !(c >> 31) && clocks.at(displayBus) & 1); }
    uint32_t get(uint32_t at)
    {
        const unsigned i = which(at);
        clocked(i);
        if (!(at & 0x7fff) && mute) return 0;
        if ((at & 0x7fff) == 0x1040 && fixed[i]) return 0x8001;
        if ((at & 0x7fff) == 0x1040) { const uint32_t s = own[i << 15 | 0x1004]; return dumb ? 0 : s >= 0x80 ? s == 0x80 && (engine || own[i << 15 | 0x2010] == 1) : s << 3; }
        if ((at & 0x7fff) == 0x234 && reading[i]) return next[i] < out[i].size() ? uint32_t(out[i][next[i]++]) << 8 : 0;
        return own[at];
    }
    void set(uint32_t at, uint32_t v)
    {
        const unsigned i = which(at), o = at & 0x7fff;
        clocked(i);
        ++writes;
        if (o >= 0x1000) {
            must(may && !(o == 0x1004 && v & 0x100));                           // never told to be idle
            if (o == 0x1004 && v == 0x80) { must(own.count(i << 15 | 0x207c) && !own[i << 15 | 0x207c]); fixed[i] = true; ++sent; must(own[i << 15 | 0x1000] & 1 && display[i] && display[i]->linked && own[i << 15 | 0x104c] == 63); }
            if (o == 0x1000 && !(v & 1)) must(own[i << 15 | 0x1004] != 0x80);   // first the picture ends
            own[at] = v;
            return;
        }
        must(o == 0x10 || o == 0x20 || (o >= 0x230 && o <= 0x240) || o == 0x24c);
        if (o == 0x10) { if (v & 1 && on(linkClocks[i].link)) { must(own[i << 15 | 0x1004] != 0x80); fixed[i] = false; } own[at] = v; return; }
        if (o == 0x20) { own[at] &= ~((v >> 1) & 0x09249249u); return; }
        if (o == 0x234) {
            reading[i] = v & 1;
            if (v >> 31) { fifo[i].clear(); next[i] = 0; }
            if (!reading[i]) fifo[i].push_back(uint8_t(v >> 8));
            return;
        }
        own[at] = v;
        if (o == 0x238 && v & 1u << 9) go(i, v);
    }
    // The pairs of lanes when a pattern goes out: the picture's are set as Qualcomm's corrected order leaves them, with the strength the same in both
    // places; and the pair that USB 3 has is as it was. A is USB 3's while the plug is the usual way round.
    // With four lanes nothing is left for USB 3, so after that it does not matter.
    bool whole[2]{};
    void paired(unsigned i)
    {
        auto &phy = m.chip[i].phy;
        const unsigned n = (own[i << 15 | 0x1008] >> 4 & 3) + 1;
        const bool turned = phy[0x241c] == 0x4c;
        must(turned || phy[0x241c] == 0x5c);
        whole[i] |= n == 4;
        for (const unsigned lane : {0x4000u, 0x5000u}) {
            if (n == 4 || (lane == 0x4000) == turned) {
                must(phy[lane + 0xa8] == 0x80 && phy[lane + 0xac] == 0x8e && phy[lane + 0xd8] == 1 && phy[lane + 0x5c] == 0x87 && phy[lane + 0x54] == 0x0a);
                must(phy[lane + 0xb4] == (n == 1 ? 0x13 : 0x30) && phy[lane + 0xb0] == (n == 1 ? 0x3e : 0x3f) && phy[lane + 0x70] & 0x20);
                must(phy[0x24e0] == (phy[lane + 0x70] & 0x1f) && phy[0x24e4] == phy[0x24e0]);
            } else if (!whole[i]) for (const unsigned at : {0x54u, 0x5cu, 0x60u, 0x70u, 0xb0u, 0xb4u, 0xccu, 0x130u}) must(phy[lane + at] == ((lane == 0x4000 ? at * 7 + 3 : at * 5 + 1) & 255));
        }
        must(phy[0x2418] == (n == 4 ? 0x7d : turned ? 0x6d : 0x75));
    }
    void go(unsigned i, uint32_t v)
    {
        // The wire: the PHY's part for it is on, in its mode, out of its reset, and set as this version needs it.
        auto &phy = m.chip[i].phy;
        must(own[i << 15 | 0x230] == 1 && phy[0] & 2 && !(phy[0x1c] & 3) && !(phy[0x110] & 1));
        must(phy[0x2428] == 6);                                                 // any other value, and it comes and goes
        must((phy[0x2418] & 0x65) == 0x65 && (may || phy[0x2418] == 0x7d) && phy[0x20dc] == 0x17 && phy[0x22f4] == 0x3f && phy[0x2424] == 0x13 && phy[0x2434] == 0x26 && phy[0x2440] == 0xb7 && phy[0x2454] == 0x1f);
        auto &status = own[i << 15 | 0x20];
        Display *d = display[i];
        must(fifo[i].size() >= 4);
        const uint8_t *h = fifo[i].data();
        const bool reads = h[0] & 0x10, i2c = v & 1u << 8;
        const uint32_t at = uint32_t(h[0] & 15) << 16 | h[1] << 8 | h[2], n = h[3] + 1u;
        must(!(h[0] & 0xe0) && n <= 16 && fifo[i].size() == 4 + (reads ? 0 : n) && (i2c == !!(v & 1u << 10)));
        if (!d || d->silent) { status |= 1u << 9; return; }
        ++d->asked;
        if (d->defers) { --d->defers; status |= 1u << (i2c ? 21 : 12); return; }
        out[i] = {0};
        if (i2c) {
            must(at == 0x50);
            if (d->deaf) { status |= 1u << 18; return; }
            must((d->dpcd[0x600] & 7) == 1);                                    // it sleeps
            if (reads) { must(!(v & 1u << 11)); for (unsigned k = 0; k < n; ++k) out[i].push_back(d->edid[(d->pointer + k) & 255]); d->pointer += n; }
            else { must(n == 1 && v & 1u << 11); d->pointer = h[4]; }
        } else if (reads) for (unsigned k = 0; k < n; ++k) out[i].push_back(d->dpcd.count(at + k) ? d->dpcd[at + k] : 0);
        else if (at == 0x270) { must(may && n == 1 && h[4] < 2); d->dpcd[0x246] = h[4] ? 0x21 : 0x20; }
        else if (at == 0x600) { must(n == 1 && h[4] == 1); d->dpcd[at] = 1; ++d->sleeps; }     // without a link the only word that may be written
        else {
            must(may);
            must((at >= 0x100 && at < 0x108) || at == 0xf0003 || (at >= 0xf0010 && at < 0xf0015));
            for (unsigned k = 0; k < n; ++k) d->dpcd[at + k] = h[4 + k];
            // The pattern goes out before the display is told to look at it.
            for (const uint32_t p : {0x102u, 0xf0010u}) if (at <= p && at + n > p) {
                const uint8_t code = d->dpcd[p] & 15;
                if (code) paired(i);
                if (code) must(own[i << 15 | 0x1004] == (code == 7 ? 8u : 1u << (code - 1)) && own[i << 15 | 0x1000] & 1);
                d->trained(p, d->dpcd[p], true);
            } else if (at == p + 1) d->trained(p, d->dpcd[p], false);
        }
        status |= 1u << 3;
    }
};

int main()
{
    static_assert(Screen<Bus<Machine>>::place(0x3fc) == 0x3fc && Screen<Bus<Machine>>::place(0x400) == 0x1000 && Screen<Bus<Machine>>::place(0xffc) == 0x1bfc &&
                  Screen<Bus<Machine>>::place(0x1000) == 0x2000 && Screen<Bus<Machine>>::place(0x13fc) == 0x23fc && Screen<Bus<Machine>>::place(0x1400) == UINT32_MAX &&
                  Screen<Bus<Machine>>::place(0x401) == UINT32_MAX);
    unsigned seen = 0, refused = 0, failed = 0, desks = 0, lost = 0;
    for (unsigned i = 0; i < ports; ++i) {
        std::function<int(Machine &, Controllers &, Display &, Trial<Machine> &)> run = [i](auto &, auto &, auto &, auto &t) { return t.screen(i); };
        auto with = [&](auto change, auto after) {
            auto m = std::make_unique<Machine>();
            Controllers c(*m);
            Display d;
            m->screens = {[&](bool clocks, uint32_t at) { return clocks ? c.clockGet(at) : c.get(at); }, [&](bool clocks, uint32_t at, uint32_t v) { clocks ? c.clockSet(at, v) : c.set(at, v); }};
            c.display[i] = &d;
            m->acting = i;
            // As the machine has it with a dock: USB 3 alone, and the display's part in the hands of the hardware (measured on port 1).
            auto &phy = m->chip[i].phy;
            phy[0] = 1; phy[0x1c] = 0x15; phy[0x100] = 0; phy[0x110] = 1;
            auto t = std::make_unique<Trial<Machine>>(*m);
            t->plugged_.plug[i] = {1, 0, 3, 0xc4, 0xff01, 0xff01, 1};
            change(*m, c, d, *t);
            const auto was = phy;
            const auto clocks = c.clocks;
            const auto gcc = m->chip[i].gcc;
            m->chip[i].shown = [&c] { if (c.may) c.check(); };
            const int good = run(*m, c, d, *t);
            m->chip[i].shown = nullptr;
            must(!c.engine);
            for (const LinkClocks &l : linkClocks) must(!c.on(l.link) && !c.on(l.pixel) && !c.on(l.half) && !(c.clocks[l.linkRoot + 4] >> 8) && !(c.clocks[l.pixelRoot + 4] >> 8));
            // Whatever came of it: the PHY and the clocks are as they were, but for the registers of the display's own part, which is off.
            same(gcc, m->chip[i].gcc, {}, "gcc");
            must(!t->hands[i] && m->said.size() < 12000 && !m->has("SECRET") && !m->has("12345678") && !m->has("78563412"));
            for (const auto &[at, v] : was) if (at < 0x2000 || at >= 0x2500) must(phy[at] == v);
            if (phy.count(0x2418) && phy[0x2418] != 2) { fprintf(stderr, "%s", m->said.c_str()); abort(); }
            must((c.clocks[i ? 0x8080 : 0x8064] & 1) == (clocks.at(i ? 0x8080 : 0x8064) & 1));
            after(good, *m, c, d, *t);
        };
        auto nothing = [](auto &...) {};
        with(nothing, [&](bool good, Machine &m, Controllers &c, Display &d, Trial<Machine> &t) {
            if (!good) fputs(m.said.c_str(), stderr);
            must(good && m.has("revision=12 rate=5400 lanes=4") && m.has("maker=SAM product=1234 name=\"TEST SCREEN\" year=2024 bytes=256"));
            must(m.has("mode 3840x2160 59997 mHz 533250 kHz") && m.has("mode 1920x1080") && m.has(", too much for the cable") && d.sleeps == 1);
            must(m.marks.front() == "screen clock" && m.marks.back() == "screen off" && m.marks.size() == 7);
            // Two lanes of 5.4 Gbit/s are too few for that at 60 Hz, so it would be the largest that fits.
            must(m.has("would show") && !m.has("would show 3840x2160"));
            const unsigned was = c.writes;
            must(t.screen(i) && c.writes > was);                                // and once more
            ++seen;
        });
        with([&](Machine &, Controllers &c, Display &d, Trial<Machine> &t) { d.dpcd[1] = 0x1e; d.defers = 9; c.clocks[i ? 0x829c : 0x8238] = 0x105; t.plugged_.plug[i].flags = 0xc3; t.plugged_.plug[i].use = 2; },
             [&](bool good, Machine &m, Controllers &, Display &, auto &) { must(good && m.has("rate=8100") && m.has("would show 3840x2160 60000")); ++seen; });
        with([&](Machine &, Controllers &c, Display &d, auto &) { d.edid[126] = 0; Display::whole(d.edid); c.clocks[i ? 0x8080 : 0x8064] = 1; },
             [&](bool good, Machine &m, Controllers &, Display &, auto &) { must(good && m.has("bytes=128")); ++seen; });
        // Nothing is written to a PHY or a clock when it is refused.
        auto no = [&](const char *why, auto change) {
            with([&](Machine &m, Controllers &c, Display &d, Trial<Machine> &t) { change(m, c, d, t); },
                 [&](bool good, Machine &m, Controllers &c, Display &, auto &) { must(!good && !m.writes && !c.writes && m.has(why)); ++refused; });
        };
        no("no display in it", [&](Machine &, Controllers &, Display &, Trial<Machine> &t) { t.plugged_.plug[i].flags = 0x84; });
        no("no display in it", [&](Machine &, Controllers &, Display &, Trial<Machine> &t) { t.plugged_.plug[i].use = 4; });
        no("no display in it", [&](Machine &, Controllers &, Display &, Trial<Machine> &t) { t.plugged_.plug[i].mode = 0x8087; });
        no("the PHY has no power", [&](Machine &m, Controllers &, Display &, auto &) { m.chip[i].gcc[port[i].usb3Aux] = 1u << 31; });
        no("the PHY is in its reset", [&](Machine &m, Controllers &, Display &, auto &) { m.chip[i].gcc[port[i].dpPhyBcr] = 1; });
        no("on USB 3's fast side", [&](Machine &m, Controllers &, Display &, auto &) { m.usb[i][0x440] |= 1; });
        no("rc=-1 ", [&](Machine &, Controllers &c, Display &, auto &) { c.clocks[displayBus] = 1u << 31; });
        no("rc=-2 ", [&](Machine &m, Controllers &, Display &, auto &) { m.chip[i].phy[0] = 4; });
        // On the way.
        auto bad = [&](const char *why, auto change) {
            with([&](Machine &m, Controllers &c, Display &d, Trial<Machine> &t) { change(m, c, d, t); },
                 [&](bool good, Machine &m, Controllers &, Display &, auto &) { if (good || !m.has(why)) { fputs(m.said.c_str(), stderr); abort(); } must(m.marks.back() == "screen off"); ++failed; });
        };
        bad("rc=-3 ", [&](Machine &, Controllers &c, Display &, auto &) { c.stuck = true; });
        bad("rc=-4 ", [&](Machine &, Controllers &c, Display &, auto &) { c.mute = true; });
        bad("says nothing: -5", [&](Machine &, Controllers &, Display &d, auto &) { d.silent = true; });
        bad("says nothing: -5", [&](Machine &, Controllers &c, Display &, auto &) { c.display[i] = nullptr; });
        bad("no description: -6", [&](Machine &, Controllers &, Display &d, auto &) { d.deaf = true; });
    }
    for (unsigned i = 0; i < ports; ++i) {
        // The driver that has the pictures, as strict as the engine is: the link sends before it begins, and still does when it ends.
        struct Pictures {
            Controllers *c = nullptr; Machine *m = nullptr; Trial<Machine> *t = nullptr; unsigned port = 0; surface6::ScreenShare share{};
            unsigned begun = 0, online = 0, gone = 0, kept = 0, mode = 99; int refuses = 0; bool deaf = false;
            uint64_t until = 0; std::function<void(Pictures &)> once{};
        };
        using Offer = surface6::ScreenOffer;
        auto desk = [&](auto change, auto after) {
            auto m = std::make_unique<Machine>();
            Controllers c(*m);
            Display d;
            c.may = true;
            m->screens = {[&](bool clocks, uint32_t at) { return clocks ? c.clockGet(at) : c.get(at); }, [&](bool clocks, uint32_t at, uint32_t v) { clocks ? c.clockSet(at, v) : c.set(at, v); }};
            c.display[i] = &d;
            m->acting = i;
            auto &phy = m->chip[i].phy;
            phy[0] = 1; phy[0x1c] = 0x15; phy[0x100] = 0; phy[0x110] = 1; phy[0x2418] = 2;
            phy[0x10] = i ? 3 : 2;                                              // in the second port the plug is the other way round, as with the real dock
            auto t = std::make_unique<Trial<Machine>>(*m);
            t->plugged_.plug[i] = {1, uint8_t(i), 3, 0xc4, 0xff01, 0xff01, 1};
            Pictures p;
            p.c = &c; p.m = m.get(); p.t = t.get(); p.port = i;
            p.until = 30000000;
            p.share.begin = [](void *w, const Offer *o, unsigned n) {
                auto &p = *static_cast<Pictures *>(w);
                must(n < o->count && o->intf == (p.port ? 4u : 0u) && p.c->own[p.port << 15 | 0x1004] == 0x80 && p.c->on(linkClocks[p.port].pixel) && !p.c->engine);
                // Two pixels with each clock: half of the mode's rate, and as much more as the PHY's spreading takes away.
                const auto &c = linkClocks[p.port];
                const uint32_t M = p.c->clocks[c.pixelRoot + 8], N = (~p.c->clocks[c.pixelRoot + 0xc] & 0xffff) + M;
                const double khz = double(p.t->link_dp[p.port].rate.vcoDivKhz) * M / N, want = o->mode[n].kHz / 2.0 * 1.002235;
                must(khz > want * 0.9999 && khz < want * 1.0001 && p.c->own[p.port << 15 | 0x2014] & 0x10);
                ++p.begun;
                if (p.refuses) return p.refuses;
                p.c->engine = true;
                return 0;
            };
            p.share.online = [](void *w, const Offer *, unsigned n) { auto &p = *static_cast<Pictures *>(w); must(p.c->engine); ++p.online; p.mode = n; return p.deaf ? -45 : 0; };
            p.share.end = [](void *w, bool gone) { auto &p = *static_cast<Pictures *>(w); must(!p.c->engine || p.c->own[p.port << 15 | 0x1004] == 0x80); p.c->engine = false; ++(gone ? p.gone : p.kept); };
            p.share.who = &p;
            change(*m, c, d, *t, p);
            const auto was = phy;
            m->chip[i].shown = [&c] { c.check(); };
            const int rc = t->desktop(i, p.share, [&](uint64_t us) { if (p.once && us > 3000000) { auto f = p.once; p.once = nullptr; f(p); } return us < p.until; });
            m->chip[i].shown = nullptr;
            must(!c.engine && !t->hands[i] && !m->has("SECRET") && !m->has("78563412") && m->said.size() < 20000);
            for (const LinkClocks &l : linkClocks) must(!c.on(l.link) && !c.on(l.pixel) && !c.on(l.half) && !(c.clocks[l.linkRoot + 4] >> 8) && !(c.clocks[l.pixelRoot + 4] >> 8));
            for (const auto &[at, v] : was) if (at < 0x2000 || at >= 0x2500) if (phy[at] != v) { fprintf(stderr, "%x: %x, was %x\n%s", at, phy[at], v, m->said.c_str()); abort(); }
            must(phy[0x2418] == 2 && !(c.clocks[i ? 0x8080 : 0x8064] & 1));
            must(!t->offer.serial || t->offer.serial == 0x12345678);
            after(rc, *m, c, d, *t, p);
        };
        auto expect = [&](bool good, Machine &m) { if (!good) { fputs(m.said.c_str(), stderr); abort(); } };
        // The dock of the first test: two lanes of 5.4 Gbit/s, so 3840x2160 goes at 30 Hz, and 1920x1080 at 60 is offered beside it.
        desk([](Machine &, Controllers &, Display &d, auto &, auto &) { d.three(); },
             [&](int rc, Machine &m, Controllers &c, Display &d, auto &t, Pictures &p) {
                 expect(rc == 0 && p.begun == 1 && p.online == 1 && p.gone == 1 && !p.kept && d.trainings == 1 && c.sent == 1, m);
                 expect(t.offer.count == 2 && t.offer.mode[0].width == 3840 && t.offer.mode[0].hz() == 30 && t.offer.mode[1].width == 1920 && t.offer.mode[1].hz() == 60, m);
                 expect(m.has("5400 Mbit/s x2") && t.offer.intf == (i ? 4 : 0) && !strcmp(t.offer.name, "TEST SCREEN") && t.offer.widthMm == 597, m);
                 ++desks;
             });
        // Four lanes, the plug turned over, a repeater, and a display that needs more strength.
        desk([&](Machine &m, Controllers &, Display &d, Trial<Machine> &t, auto &) {
                 t.plugged_.plug[i].flags = 0xc3; t.plugged_.plug[i].turned = 1; m.chip[i].phy[0x10] = 3; d.needs = 2; d.segment = true;
                 const uint8_t caps[8] = {0x20, 0x1e, 0x80, 0x55, 4, 0, 1, 7};
                 for (unsigned k = 0; k < 8; ++k) d.dpcd[0xf0000 + k] = caps[k];
             },
             [&](int rc, Machine &m, Controllers &, Display &d, auto &t, Pictures &p) {
                 expect(rc == 0 && p.gone == 1 && t.offer.mode[0].width == 3840 && t.offer.mode[0].hz() == 60 && m.has("5400 Mbit/s x4") && m.has("repeaters=1") && d.dpcd[0xf0003] == 0x55, m);
                 ++desks;
             });
        // Slower, and with fewer lanes, until it works.
        desk([](Machine &, Controllers &, Display &d, auto &, auto &) { d.slowest = 0x0a; }, [&](int rc, Machine &m, Controllers &, Display &, auto &t, Pictures &p) {
            expect(rc == 0 && p.gone == 1 && m.has("2700 Mbit/s x2 tries=2") && t.offer.mode[0].width == 1920, m); ++desks; });
        desk([&](Machine &, Controllers &, Display &d, Trial<Machine> &t, auto &) { t.plugged_.plug[i].flags = 0xc3; d.lanesLeft = 1; }, [&](int rc, Machine &m, Controllers &, Display &, auto &, Pictures &p) {
            expect(rc == 0 && p.gone == 1 && m.has("5400 Mbit/s x1"), m); ++desks; });
        // The system asks for another mode, and for one that is not there.
        desk([](auto &, auto &, Display &d, auto &, Pictures &p) { d.three(); p.once = [](Pictures &p) { p.share.wanted = 2; }; }, [&](int rc, Machine &m, Controllers &c, Display &d, auto &, Pictures &p) {
            expect(rc == 0 && p.begun == 2 && p.online == 2 && p.kept == 1 && p.gone == 1 && d.trainings == 1 && c.sent == 2, m); ++desks; });
        desk([](auto &, auto &, auto &, auto &, Pictures &p) { p.once = [](Pictures &p) { p.share.wanted = 9; }; }, [&](int rc, Machine &m, Controllers &, Display &, auto &, Pictures &p) {
            expect(rc == 0 && p.begun == 1, m); ++desks; });
        // The other mode does not come up: the system hears that the display is gone.
        desk([](auto &, auto &, Display &d, auto &, Pictures &p) { d.three(); p.once = [](Pictures &p) { p.share.wanted = 2; p.refuses = -44; }; }, [&](int rc, Machine &m, Controllers &, Display &, auto &, Pictures &p) {
            expect(rc == -44 && p.begun == 2 && p.kept == 1 && p.gone == 1, m); ++lost; });
        // It is pulled; its lanes get lost.
        desk([&](Machine &, Controllers &, Display &d, auto &, Pictures &p) { p.until = UINT64_MAX; p.once = [&d](Pictures &p) { p.t->plugged_.plug[p.port].flags = 0x84; d.silent = true; }; },
             [&](int rc, Machine &m, Controllers &, Display &, auto &, Pictures &p) { expect(rc == 0 && p.gone == 1, m); ++lost; });
        // Its lanes are lost: only the link is made again, and the system does not hear of it. Found within a second, for that is when a dock does it.
        desk([&](Machine &, Controllers &, Display &d, auto &, Pictures &p) { p.once = [&d](Pictures &) { d.dpcd[0x202] = 0; }; },
             [&](int rc, Machine &m, Controllers &c, Display &d, auto &, Pictures &p) {
                 expect(rc == 0 && p.begun == 2 && p.online == 2 && p.kept == 1 && p.gone == 1 && d.trainings == 2 && c.sent == 2 && m.has("once more") && m.has("link again rc=0"), m); ++desks; });
        // It does not answer any more, or comes back slower: then it is gone for the system, once. And when it is lost again and again, that ends too.
        desk([&](Machine &, Controllers &, Display &d, auto &, Pictures &p) { p.until = UINT64_MAX; p.once = [&d](Pictures &) { d.dpcd[0x202] = 0; d.silent = true; }; },
             [&](int rc, Machine &m, Controllers &, Display &, auto &, Pictures &p) { expect(rc < 0 && p.begun == 1 && p.kept == 1 && p.gone == 1, m); ++lost; });
        desk([&](Machine &, Controllers &, Display &d, auto &, Pictures &p) { p.until = UINT64_MAX; p.once = [&d](Pictures &) { d.dpcd[0x202] = 0; d.dpcd[1] = 0x0a; }; },
             [&](int rc, Machine &m, Controllers &, Display &, auto &, Pictures &p) { expect(rc == 1 && p.begun == 1 && p.kept == 1 && p.gone == 1, m); ++lost; });
        static std::function<void(Pictures &)> always;
        desk([&](Machine &, Controllers &, Display &d, auto &, Pictures &p) { p.until = UINT64_MAX; always = [&d](Pictures &p) { d.dpcd[0x202] = 0; p.once = always; }; p.once = always; },
             [&](int rc, Machine &m, Controllers &, Display &, auto &, Pictures &p) { expect(rc == 1 && p.begun == 4 && p.kept == 3 && p.gone == 1, m); ++lost; });
        // A dock that offers half its rate at first. When it says later that it can do more, the link is made once more; when it only says something, not.
        desk([&](Machine &, Controllers &, Display &d, auto &, Pictures &p) { d.dpcd[1] = 0x0a; p.until = UINT64_MAX; p.once = [&d](Pictures &p) { d.dpcd[1] = 0x14; ++p.t->plugged_.plug[p.port].events; }; },
             [&](int rc, Machine &m, Controllers &, Display &, auto &, Pictures &p) { expect(rc == 1 && p.gone == 1 && m.has("2700 Mbit/s") && m.has("abilities 12 14"), m); ++lost; });
        desk([&](Machine &, Controllers &, Display &d, auto &, Pictures &p) { d.dpcd[1] = 0x0a; p.once = [](Pictures &p) { ++p.t->plugged_.plug[p.port].events; }; },
             [&](int rc, Machine &m, Controllers &, Display &, auto &, Pictures &) { expect(rc == 0 && !m.has("abilities"), m); ++desks; });
        // It never comes to a picture. Everything is put back all the same.
        auto never = [&](int why, auto change) {
            desk(change, [&](int rc, Machine &m, Controllers &c, Display &, auto &, Pictures &p) { if (rc != why) fprintf(stderr, "%d, not %d\n", rc, why); expect(rc == why && !p.gone && !c.sent + p.begun <= 1u, m); ++lost; });
        };
        never(-40, [](auto &, auto &, auto &, auto &, Pictures &p) { p.share.who = nullptr; });
        never(-42, [&](auto &, auto &, auto &, Trial<Machine> &t, auto &) { t.plugged_.plug[i].flags = 0; });
        never(-50, [](auto &, auto &, Display &d, auto &, auto &) { d.silent = true; });
        never(-22, [&](Machine &m, auto &, auto &, auto &, auto &) { m.chip[i].fault = "display"; });
        never(-71, [](auto &, auto &, Display &d, auto &, auto &) { d.lanesLeft = 0; });
        never(-110, [](auto &, Controllers &c, auto &, auto &, auto &) { c.dumb = true; });
        never(-41, [](auto &, auto &, auto &, auto &, Pictures &p) { p.refuses = -41; });
        desk([](auto &, auto &, auto &, auto &, Pictures &p) { p.deaf = true; }, [&](int rc, Machine &m, Controllers &, Display &, auto &, Pictures &p) { expect(rc == -45 && p.gone + p.kept == 1, m); ++lost; });
    }
    printf("usb4 screen: %u displays, %u refusals, %u failures; %u desktops, %u of them lost or never there\n", seen, refused, failed, desks + lost, lost);
}
