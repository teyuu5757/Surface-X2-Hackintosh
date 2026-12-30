// SPDX-License-Identifier: MIT
// The start and the stop of both USB4 routers (drivers/usb4) on a model of the chip that is as strict as the real one is known to be: what hangs
// or restarts the machine there ends the test here. The model is ours and proves the order, not the hardware's answers.
#include <assert.h>
#include <map>
#include <set>
#include <stdio.h>
#include <string>
#include <vector>
#include "../../drivers/usb4/Usb4Router.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-usb4/X1EUsb4NhiRuntime.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-usb4/X1EUsb4Root.h"
using namespace surface_usb4;

#define must(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); abort(); } } while (0)

struct Chip {
    using Words = std::map<uint32_t, uint32_t>;
    const Port &p;
    const Micro &m;
    Words gcc, tcsr, tlmm, rtr, phy;
    std::set<uint32_t> gccMine;                             // what this port may touch
    uint64_t us = 0;
    unsigned auxWrites[2]{}, polls = 0;
    std::vector<uint32_t> commands;
    std::string fault;                                      // which part does not work
    bool quadruple = false, recalibrate = false;
    unsigned pcsResets = 0;
    bool taken4 = false;                                    // USB4 was in the PHY

    explicit Chip(const Port &port) : p(port), m(*port.mcu)
    {
        for (const uint32_t at : {p.bcr, p.misc, p.usb4PhyBcr, p.dpPhyBcr, p.usb3PhyBcr, p.usb3PhyPhyBcr, p.tunnelBcr, p.gdscr, p.gdscr + 4, p.usb30Gdscr, p.phyGdscr,
                                  p.tunnelGdscr + 4, p.masterRoot, p.masterRoot + 4, p.tmuRoot, p.tmuRoot + 4, p.sidebandRoot, p.sidebandRoot + 4, p.usb3AuxRoot,
                                  p.usb3AuxRoot + 4, p.aggre, p.cfgAhb, p.master, p.sideband, p.tmu, p.sys, p.micro, p.dp0, p.dp1, p.usbPipe, p.rx0, p.rx1, p.p2rr2p,
                                  p.usb3Aux, p.usb3ComAux, p.usb3Pipe, p.rx0Mux, p.rx1Mux, p.p2rr2pMux, p.sysMux, pllVotes, pll7, pll8, busVotes, pipeVotes, tunnelVotes})
            must(gccMine.insert(at).second);                // and no two are the same
        for (const uint32_t c : {p.aggre, p.cfgAhb, p.master, p.sideband, p.tmu, p.sys, p.micro, p.dp0, p.dp1, p.usbPipe, p.rx0, p.rx1, p.p2rr2p}) gcc[c] = 1u << 31;
        gcc[p.usbPipe] |= 2;
        gcc[p.gdscr] = 1;
        gcc[p.usb30Gdscr] = gcc[p.phyGdscr] = 1u << 31;
        gcc[tunnelVotes] = 0xff;
        gcc[p.p2rr2pMux] = gcc[p.sysMux] = 2;               // and the receivers' from the PHY: nothing is right by chance
        for (const uint32_t c : {p.usb3Aux, p.usb3ComAux, p.usb3Pipe}) gcc[c] = 1;
        // USB 3 as the firmware leaves it.
        phy = {{0x00, 3}, {0x08, 1}, {0x10, 2}, {0x100, 1}, {0x108, 1}, {0x10c, port.clkref ? 1u : 0u}, {0x110, 1}, {0x1600 + 0x40, 1}, {0x1600 + 0x44, 3}};
        for (uint32_t i = 0; i < 0x700; i += 4) { phy[0x4000 + i] = (i * 7 + 3) & 255; phy[0x5000 + i] = (i * 5 + 1) & 255; }
        for (uint32_t i = 0; i < 0x300; i += 4) phy[0x1000 + i] = (i * 3 + 9) & 255;
        for (uint32_t i = 0x100; i < 0x300; i += 4) phy[0x1600 + i] = (i + 5) & 255;
        for (const unsigned pin : {163u, 164u, 165u, 172u, 173u, 174u}) { tlmm[pin * 4096] = 0x200 + pin; tlmm[pin * 4096 + 4] = pin & 3; }
        fresh();
    }

    // After its reset: the sideband waits, and the adapters are off.
    void fresh() { rtr = {{0x1200c, 1u << 31}, {0xd000, 0x1fu << 19}}; }
    bool bit(uint32_t at, uint32_t mask) { return gcc[at] & mask; }
    bool runs(uint32_t c) { return bit(c, 1) && !bit(c, 1u << 31); }
    std::vector<std::string> marks;
    void mark(const char *what) { marks.push_back(what); }
    void udelay(unsigned n) { us += n; must(us < 60000000); }

    uint32_t gccRd(uint32_t at) { must(gccMine.count(at)); return gcc[at]; }
    void gccWr(uint32_t at, uint32_t v)
    {
        must(gccMine.count(at));
        const uint32_t old = gcc[at];
        const bool roots = at == p.masterRoot || at == p.tmuRoot || at == p.sidebandRoot || at == p.usb3AuxRoot;
        if (roots) { gcc[at] = fault == "root" ? v : v & ~1u; return; }
        gcc[at] = v;
        if (at == p.gdscr) {
            must(!(v & 1) || (gcc[p.sysMux] & 3) == 0);
            const bool on = !(v & 1) && !bit(p.bcr, 1) && fault != "power";
            gcc[at] = (v & 0x7fffffff) | (on ? 1u << 31 : 0);
            gcc[at + 4] = on ? 1u << 16 : 1u << 15;
        }
        if (at == tunnelVotes) gcc[p.tunnelGdscr + 4] = !(v & p.tunnelVote) && !bit(p.tunnelBcr, 1) && fault != "tunnel" ? 1u << 16 : 0;
        if (at == tunnelVotes) must((v | p.tunnelVote) == (old | p.tunnelVote));                                // nobody else's vote
        if (at == pllVotes) { must((v & 1u << 7) && (v & 1u << 8)); gcc[pll7] = 1u << 31; gcc[pll8] = fault == "pll" ? 0 : 1u << 31; }
        if (at == p.rx0Mux) must(!bit(p.rx0, 1));
        if (at == p.rx1Mux) must(!bit(p.rx1, 1));
        for (const uint32_t c : {p.aggre, p.cfgAhb, p.master, p.sideband, p.tmu, p.sys, p.micro, p.usb3Aux, p.usb3ComAux})
            if (at == c) {
                if (v & 1) must(bit(p.gdscr, 1u << 31) || c == p.usb3Aux || c == p.usb3ComAux);
                const bool stuck = fault == "clock" && c == p.tmu;
                gcc[at] = (v & 0x7fffffff) | ((v & 1) && !stuck ? 0 : 1u << 31);
            }
        if (at == p.bcr && (v & 1)) { fresh(); if (fault == "after reset") gcc[p.sys] |= 1u << 31; }
        if (at == p.usb4PhyBcr && v & 1) must((gcc[p.rx0Mux] & 3) == 2 && (gcc[p.rx1Mux] & 3) == 2);           // or their clocks stand still
        if ((at == p.usb3PhyBcr || at == p.usb3PhyPhyBcr) && v & 1) { const auto kept = always(); phy = kept; }
    }
    Words always() const { Words w; for (const uint32_t at : {0x100u, 0x104u, 0x108u, 0x10cu, 0x110u}) if (phy.count(at)) w[at] = phy.at(at); return w; }

    uint32_t tcsrRd(uint32_t at) { must(at == route || (p.clkref && at == p.clkref)); return tcsr[at]; }
    void tcsrWr(uint32_t at, uint32_t v) { must(at == route || (p.clkref && at == p.clkref)); tcsr[at] = v; }
    void pin(uint32_t at) const
    {
        const uint32_t n = at >> 12, from = &p == &port[0] ? 163 : 172;
        must(!(at & 0xffb) && n >= from && n < from + 3);
    }
    uint32_t tlmmRd(uint32_t at) { pin(at); return tlmm[at]; }
    void tlmmWr(uint32_t at, uint32_t v) { pin(at); tlmm[at] = v; }

    // The router: without power, clocks or with its reset held, the machine restarts; and the newer one's far registers need the tunnel too.
    void there(uint32_t at)
    {
        must(at % 4 == 0 && at < routerBytes);
        must(bit(p.gdscr, 1u << 31) && !bit(p.bcr, 1) && runs(p.cfgAhb) && runs(p.aggre) && runs(p.master) && runs(p.sys));
        if (at >= 0xe030 && at < 0x10000) must(bit(p.tunnelGdscr + 4, 1u << 16));
        if (at >= 0x82000) must(bit(p.tunnelGdscr + 4, 1u << 16));
    }
    uint32_t rtrRd(uint32_t at)
    {
        there(at);
        if (at == hostCaps) return fault == "caps" ? 0 : 3;
        if (at == 0x1200c && fault == "sideband") return 1u << 31;
        if (at == m.ram + 0x40 && fault == "read back") return rtr[at] ^ 1;
        if (at == m.control + 0xc && rtr[at] && fault != "mailbox" && ++polls % 3 == 0) rtr[at] = 0;
        return rtr[at];
    }
    void rtrWr(uint32_t at, uint32_t v)
    {
        there(at);
        const bool ran = rtr[m.control] & 1;
        if (at >= m.ram && at < m.ram + m.ramBytes) must(!ran);                                                // its program while it runs
        if (at == m.control + 0xc) { must(ran && rtr[0x18] == 1u << 24 && !rtr[at]); commands.push_back(v); }
        rtr[at] = v;
        if (at != m.control) return;
        if (v & 1 && !ran) launched();
        if (!(v & 1)) rtr[0x18] = 0;
    }
    void launched()
    {
        // All that its start needs.
        must(tcsr[route] == 1u << (&p - port));
        must(phy[0x3800] == 0 && phy[0x3800 + 0x44] == 3 && phy[0] == 4);
        must((gcc[p.rx0Mux] & 3) == 0 && runs0(p.rx0) && runs0(p.rx1));
        must(bit(p.sys, 1u << 14) && bit(p.micro, 1u << 14) == m.second);
        must(rtr[0x80c8] == 0x40000 && rtr[0x8148] == 250000 && rtr[0x8144] == 4000 && (rtr[0x81004] & 1) && (rtr[0x81018] & 1) && !(rtr[0x81000] & 1));
        must((rtr[0xd000] & 0x1fu << 19) == (m.second ? 3u << 22 : 3u << 19));
        must(!m.second || ((rtr[0x2058] & 0xcf) == 0xc && (rtr[0x3058] & 0xcf) == 0xc && (rtr[0x8010] >> 24) == 0x20 && (rtr[0xd000] & 0x7800) == 0x6000));
        must(!(rtr[0x1200c] >> 31));
        phy[0x10c] = 0;                                     // its program takes the PHY's USB4 part for itself
        if (fault == "microcontroller") return;
        rtr[0x18] = 1u << 24;
        rtr[m.control + 0x10] = fault == "shared" ? m.ramBytes : 0x4000;
    }
    bool runs0(uint32_t c) { return bit(c, 1); }

    void alive()
    {
        must(bit(p.usb30Gdscr, 1u << 31) && bit(p.phyGdscr, 1u << 31) && runs(p.usb3Aux) && runs(p.usb3ComAux));
        must(!bit(p.usb3PhyBcr, 1) && !bit(p.usb3PhyPhyBcr, 1) && !bit(p.usb4PhyBcr, 1));
        must(!p.clkref || tcsr[p.clkref] & 1);
    }
    uint32_t phyRd(uint32_t at)
    {
        alive();
        must(at % 4 == 0 && at < phyBytes);
        uint32_t v = phy[at];
        if (at == 0x3814) v = fault == "phy" ? 0x41 : 0x01;
        if (at == 0x381c) v = recalibrate ? 6 : 0;
        if (at == 0x4728 || at == 0x5728) v = fault == "calibration" ? 0x11 : pcsResets > 2 ? 0x20 : 0x10;
        return quadruple && at >= 0x1000 ? (v & 255) * 0x01010101u : v;
    }
    void phyWr(uint32_t at, uint32_t v)
    {
        alive();
        must(v < 256 && at % 4 == 0 && at < phyBytes && at != 0x3814 && at != 0x1614);
        // Nothing of USB4 is written any more once it was let go, but its own reset and the calibration's request.
        const bool free = phy.count(0x3800) && phy[0x3800] == 0 && phy.count(0x3844) && phy[0x3844] == 3;
        if (free && at >= 0x3000 && at < 0x6000) must(at == 0x3800 || at == 0x4350 || at == 0x5350 || at == 0x3844 || at == 0x3840);
        if (at == 0x3844 && v == 3) must(phy[0x41a4] == receiver && phy[0x51a4] == receiver && phy[0x5898] == 0x77 && phy[0x3800] == 0);
        if (at == 0x3800 && v == 1) { ++pcsResets; taken4 = true; }
        phy[at] = v;
    }
    void auxWr(unsigned which, uint32_t at, uint32_t v)
    {
        alive();
        must(which < 2 && (which == 0 || p.aux2) && ((at == 0x1c && v == 0) || (at == 0x24 && v == 0x4e)));
        ++auxWrites[which];
    }
};

// Two pieces, as long as the real program; its sum is taken for right.
static std::vector<uint8_t> program(const Port &p)
{
    std::vector<uint8_t> f(p.firmwareBytes);
    auto put = [&f](size_t at, uint32_t v) { for (unsigned i = 0; i < 4; ++i) f[at + i] = uint8_t(v >> 8 * i); };
    const uint32_t words = p.firmwareBytes / 4 - 4, one = words / 2;
    put(0, 0);
    put(4, one);
    for (uint32_t i = 0; i < one; ++i) put(8 + 4 * i, i * 2654435761u);
    put(8 + 4 * one, one * 4 + 64);
    put(12 + 4 * one, words - one);
    for (uint32_t i = one; i < words; ++i) put(16 + 4 * i, i * 2246822519u);
    return f;
}
static const Port *asked;
static void sum(const uint8_t *, size_t, uint8_t *out) { for (unsigned i = 0; i < 32; ++i) out[i] = asked->firmwareSum[i]; }

static void same(const Chip::Words &a, Chip::Words b, std::set<uint32_t> but, const char *what)
{
    for (const auto &[at, v] : a) if (!but.count(at) && b[at] != v) { fprintf(stderr, "%s %#x: was %#x, is %#x\n", what, at, v, b[at]); abort(); }
}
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
