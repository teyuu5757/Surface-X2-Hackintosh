// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The start and the stop of both USB4 routers (drivers/usb4) on the model of the chip.
#include "Chip.h"

static void asBefore(const Chip &was, Chip &c)
{
    const Port &p = c.p;
    // What stop() leaves on purpose: the switches and what feeds them, and the roots, which nobody uses.
    same(was.gcc, c.gcc, {p.gdscr, p.gdscr + 4, p.tunnelGdscr + 4, tunnelVotes, pllVotes, pll7, pll8, busVotes, p.masterRoot, p.masterRoot + 4, p.tmuRoot, p.tmuRoot + 4,
                          p.p2rr2pMux, p.sysMux, p.rx0Mux, p.rx1Mux}, "gcc");
    same(was.phy, c.phy, {0x10c}, "phy");
    must(c.phy[0x10c] == 1 || !c.taken4);
    same(was.tlmm, c.tlmm, {}, "pads");
    must(!(c.tcsr[route]) && !(c.gcc[p.bcr] & 1) && !(c.gcc[p.misc]));
}

template<class F> static void each(F f) { for (unsigned i = 0; i < ports; ++i) { asked = &port[i]; f(i, port[i]); } }

int main()
{
    unsigned starts = 0, faults = 0;
    each([&](unsigned i, const Port &p) {
        const auto f = program(p);
        for (unsigned kind = 0; kind < 8; ++kind) {
            Chip c(p);
            c.quadruple = kind & 1;
            c.recalibrate = kind & 2;
            const Chip was = c;
            Router<Chip> r(c, i);
            // Twice with a stop in between: the second start finds an idle router and copies USB 3's values, not USB4's.
            for (unsigned again = 0; again < 2; ++again) {
                const int rc = r.start(f.data(), f.size(), sum, 0x12345678, kind & 4, kind & 4);
                if (rc) { fprintf(stderr, "%s: %s (%d, %#x)\n", p.name, r.step, rc, r.value); abort(); }
                must(std::string(r.step) == "ready" && r.running && r.shared == 0x4000 && r.caps == 3);
                must(c.commands.back() == (2 | 0x4421u << 8) && (c.rtr[0x82010] & 0xc) == 0xc);
                must(c.auxWrites[0] == 2 * (again + 1) && c.auxWrites[1] == (p.aux2 ? 2 * (again + 1) : 0));
                must(c.phy[0x30cc] == (kind & 4 ? 0x46 : 0x76) && c.phy[0x5250] == (kind & 4 ? 0x57 : 0x26));
                // The program and the identity are where they belong.
                for (uint32_t k = 0; k < 64; ++k) must(c.rtr[c.m.ram + 4 * k] == k * 2654435761u);
                uint8_t d[116];
                for (unsigned k = 0; k < 116; ++k) d[k] = uint8_t(c.rtr[c.m.ram + c.m.drom + (k & ~3u)] >> 8 * (k & 3));
                x1e_usb4::DromIdentity id{};
                must(x1e_usb4::parseDrom(d, 116, id) && id.uid == (0x05c6ULL << 48 | 0x123456780ULL | i) && !strcmp(id.model, "Snapdragon 01B"));
                must(c.rtr[0x801c] == uint32_t(id.uid >> 32) && c.rtr[0x8020] == uint32_t(id.uid));
                must(r.start(f.data(), f.size(), sum, 1) == -1);                                              // not twice
                must(!r.command(Router<Chip>::connected(false, true, true, false)) && c.commands.back() == (1u | 1u << 8 | 1u << 9 | 1u << 10 | 1u << 13));
                must(!r.command(Router<Chip>::gone));
                r.stop();
                must(c.commands.back() == 4 && r.restored > 0);
                must(c.marks.size() == 17 * (again + 1u) && c.marks.back() == "off");
                asBefore(was, c);
                r.stop();                                                                                      // nothing more to do
                ++starts;
            }
        }
        // Whatever does not work: the step says so, and stop() leaves the port to USB 3 as it was.
        const struct { const char *fault, *step; } broken[] = {
            {"tunnel", "tunnel's power"}, {"power", "router's power"}, {"pll", "PLLs"}, {"root", "clocks' roots"}, {"clock", "clocks"}, {"caps", "the host interface"},
            {"after reset", "system clock after the reset"}, {"sideband", "sideband"}, {"read back", "program: read back"}, {"phy", "PHY"}, {"calibration", "PHY"},
            {"microcontroller", "microcontroller"}, {"shared", "microcontroller: shared memory"}, {"mailbox", "preset"}};
        for (const auto &w : broken) {
            Chip c(p);
            c.fault = w.fault;
            c.recalibrate = !strcmp(w.fault, "calibration");
            const Chip was = c;
            Router<Chip> r(c, i);
            must(r.start(f.data(), f.size(), sum, 0x12345678) < 0);
            if (strcmp(r.step, w.step)) { fprintf(stderr, "%s: \"%s\" instead of \"%s\"\n", w.fault, r.step, w.step); abort(); }
            r.stop();
            c.fault = "";
            asBefore(was, c);
            ++faults;
        }
        // Refused before anything is touched.
        auto untouched = [&](Chip c, const std::vector<uint8_t> &g, uint32_t serial, void (*s)(const uint8_t *, size_t, uint8_t *)) {
            const Chip was = c;
            Router<Chip> r(c, i);
            must(r.start(g.data(), g.size(), s, serial) == -1);
            must(was.gcc == c.gcc && was.phy == c.phy && was.tlmm == c.tlmm && c.rtr == was.rtr);
            r.stop();
            must(was.gcc == c.gcc);
        };
        untouched(Chip(p), f, 0, sum);
        untouched(Chip(p), std::vector<uint8_t>(f.begin(), f.end() - 4), 5, sum);
        untouched(Chip(p), f, 5, [](const uint8_t *, size_t, uint8_t *) {});
        auto wrong = f;
        wrong[4] ^= 1;
        untouched(Chip(p), wrong, 5, sum);
        Chip dark(p);
        dark.gcc[p.phyGdscr] = 0;
        untouched(dark, f, 5, sum);
        // A PHY that is USB4's already belongs to somebody.
        Chip busy(p);
        busy.phy[0] = 4;
        const Chip was = busy;
        Router<Chip> r(busy, i);
        must(r.start(f.data(), f.size(), sum, 5) == -1 && !strcmp(r.step, "the PHY is in use for USB4"));
        r.stop();
        must(busy.phy == was.phy);
    });
    // The two ports share nothing but the words that both vote in.
    const Chip a(port[0]), b(port[1]);
    unsigned both = 0;
    for (const uint32_t at : a.gccMine) both += b.gccMine.count(at);
    must(both == 6);
    printf("usb4: %u starts and stops, %u faults, both ports\n", starts, faults);
}
