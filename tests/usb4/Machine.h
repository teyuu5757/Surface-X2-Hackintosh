// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The model of the whole machine for trial.cpp and link.cpp: both ports, the USB 3 controllers, the shared memory, the pads, and routers that find the
// questions in the memory only by the SMMU's tables and answer them. At the other end of the cable there can be a device (Peer), as strict as we know
// it: a Thunderbolt 3 one has nothing where USB4 has its commands, and whoever writes there ends the test. Nor does it say by which adapter it is
// reached: only the address of its answers does (measured with a JHL7440, and Linux), and whoever sets it up has to write that down for it.
#pragma once
#include <functional>
#include <stdarg.h>
#include "Chip.h"
#include "../../drivers/usb4/Usb4Trial.h"

struct Peer {
    bool old = true, turned = false, fast = true, silent = false, single = false;       // OLD: Thunderbolt 3
    unsigned needs = 1, connects = 0, looks = 0, reads = 0, events = 0, acks = 0;       // it comes up at this try
    bool up = false, quick = false, bonded = false, lost = false;
    unsigned first = 1;                                                                 // the adapter of its first lane: 3 is its other connector
    std::map<uint32_t, uint32_t> router, adapter;
    uint32_t mine[2]{}, target[2]{0x1e, 0x1e};                                          // what is wished of our lanes and of its own
    uint32_t route = 0;
    x1e_usb4::LocalDrom drom{};
    static constexpr uint32_t lane = 0x13, laneWord = 1u << 8 | 0xcu << 16 | 2u << 20;

    explicit Peer(bool thunderbolt3, unsigned lane0 = 1) : old(thunderbolt3), first(lane0)
    {
        must(describe(0x1234567, 0, drom));
        router[0] = old ? 0x15ef8086 : 0x2464174c;
        router[1] = (old ? 0 : first) << 8 | (old ? 13u : 6u) << 14 | 6u << 24;
        router[4] = (old ? 0x10u : 0x20u) << 24;
        for (unsigned k = 1; k <= (old ? 4 : 2); ++k) { adapter[k << 16 | 1] = lane; adapter[k << 16 | 2] = 1; adapter[k << 16 | 4] = old ? 60u << 20 : 0; adapter[k << 16 | lane] = laneWord; adapter[k << 16 | (lane + 1)] = 7u << 26; }
        const unsigned pcie = old ? 8 : 3;
        adapter[pcie << 16 | 1] = 0x39; adapter[pcie << 16 | 2] = 0x100102; adapter[pcie << 16 | 0x39] = 4u << 8;
        adapter[(pcie + 1) << 16 | 2] = old ? 0x100101 : 0x200102;
        for (unsigned k = 1; k < 5; ++k) adapter[k << 16 | 5] |= 9 | 9 << 11;
    }
    void heard(uint32_t command)
    {
        if (command == 6) { up = bonded = false; return; }
        if ((command & 255) != 1) return;
        ++connects;
        looks = 0;
        quick = command >> 13 & 1;
        must((command >> 8 & 1) == !old && (command >> 9 & 1) == turned && command >> 10 & 1);
        up = connects >= needs && (fast || !quick);
        if (up) { events = 1; acks = 0; }
    }
    uint32_t cs1(bool own, unsigned k)
    {
        const bool there = up && !lost && looks > 4;
        ++looks;
        return (own ? target[k] : mine[k]) | (there ? 2u : lost ? 0u : up ? 1u : 7u) << 26 | (there ? (quick ? 4u : 8u) << 16 | (bonded ? 2u : 1u) << 20 : 0);
    }
    void wish(bool own, unsigned k, uint32_t v)
    {
        (own ? target : mine)[k] = v & 0xffff & ~(1u << 15);
        if (!own && !k && v >> 15 & 1) { must((target[0] & target[1] & mine[0] & mine[1] & 0x30) == 0x30); bonded = !single; }
    }
    bool ours(unsigned k) const { return k == first || k == first + 1; }
    uint32_t get(unsigned space, unsigned k, unsigned at)
    {
        ++reads;
        if (space == 2) return router[at];
        if (!space) return path[k << 16 | at];
        if (ours(k) && at == lane) return single ? laneWord ^ 3u << 20 : laneWord;
        if (ours(k) && at == lane + 1) return cs1(true, k - first);
        return adapter[k << 16 | at];
    }
    std::map<uint32_t, uint32_t> path;                                                  // adapter << 16 | place, as the root's in Machine
    void set(unsigned space, unsigned k, unsigned at, uint32_t v)
    {
        const unsigned pcie = old ? 8 : 3;
        if (!space) { must((k == first || k == pcie) && (at == 16 || at == 17)); path[k << 16 | at] = v; return; }
        if (space == 1 && k == pcie) { must(at == 0x39 && (v & 0x7fffffff) == 4u << 8); adapter[k << 16 | at] = v; return; }
        if (space == 1) { must(ours(k) && at == lane + 1); wish(true, k - first, v); return; }
        must(space == 2 && !k);
        if (at == 1) must((v >> 20 & 7) == 1 && (v & ~(7u << 20)) == ((router[1] & ~(7u << 20)) | first << 8));
        else if (at == 2) must(v == route);
        else if (at == 3) must(v == 1u << 31);
        else if (at == 4) must(v >> 24 == router[4] >> 24 && (v & 255) == 255 && (v >> 8 & 0xffff) == (old ? 0 : 0x10));
        else {
            must(!old);
            if (at == 5) { must(v >> 31 && v >> 24 & 1); router[6] |= 1u << 25; }
            else if (at == 26) {
                must(v == (1u << 31 | 0x24));
                const uint32_t from = router[25] & 0x7ffc, words = router[25] >> 15 & 31;
                for (unsigned i = 0; i < words; ++i) { uint32_t w = 0; for (unsigned n = 0; n < 4; ++n) if (from + 4 * i + n < sizeof(drom.data)) w |= uint32_t(drom.data[from + 4 * i + n]) << 8 * n; router[9 + i] = w; }
                v &= ~(1u << 31);
            } else must(at == 25);
        }
        router[at] = v;
    }
};

struct Machine {
    enum Place : unsigned { Smem, Smmu, Tlmm, Gcc, Router0, Router1, UsbPhy, UsbAux, Tcsr, Usb0, Usb1, DispCc, Screens };
    struct Memory { volatile uint8_t *data = nullptr; uint64_t at = 0; uint32_t bytes = 0; };
    static constexpr uint32_t smemBytes = 0x20000;
    static constexpr uint64_t ramAt = 0x8d0000000;
    Chip chip[2] = {Chip(port[0]), Chip(port[1])};
    std::vector<uint32_t> smem = std::vector<uint32_t>(smemBytes / 4);
    alignas(16384) uint8_t ram[4 * 16384] = {};
    uint32_t used = 0, limit = sizeof(ram);
    std::map<uint32_t, uint32_t> smmu;
    std::map<uint32_t, uint32_t> usb[2];
    std::vector<std::string> marks;
    std::string said;
    uint64_t us = 0;
    unsigned writes = 0, held = 0, questions = 0, spoil = 0;
    unsigned got[2]{}, answered[2]{};
    bool mute = false, odd = false;
    Peer *peer[2]{};
    uint32_t place[2]{};                            // of our router in its tree
    size_t told[2]{};
    std::map<uint32_t, uint32_t> path[2], pcie[2];  // the root's paths, and whether its PCIe takes part
    // The display's clocks (true) and controllers, where a test has them (screen.cpp). Nobody else may come near them.
    struct { std::function<uint32_t(bool, uint32_t)> get; std::function<void(bool, uint32_t, uint32_t)> set; } screens;
    std::function<void()> tick = [] {};
    unsigned acting = 0;                            // the port that is being started

    Machine()
    {
        smmu = {{0, 0x00250406}, {0x24, 0x6000006f}, {0x20, 186}};
        chip[1].tcsr[port[1].clkref] = 1;           // the firmware has USB 3 running on both
        for (unsigned bank = 0; bank < 112; ++bank) smmu[0x1000 + 4 * bank] = 0x20000;
        slot(3, 0x1420, 90);
        slot(4, 0x1460, 91);
        for (unsigned i = 0; i < 2; ++i) usb[i] = {{0, 0x01200030}, {4, 0x02000840}, {0x430, 0x2a0}, {0x440, 0x2a0}};
        // The table, the partition of all with the chip's description, and the one shared with the SOCCP.
        const uint32_t toc = smemBytes - 0x1000;
        word(toc, 0x434f5424); word(toc + 4, 1); word(toc + 8, 2);
        partition(0, 0x1000, 0xfffefffe, {{137, 200}});
        partition(1, 0x4000, 19u << 16, {{478, 32}, {479, 16384}, {480, 16384}});
        word(0x1000 + 48, 19); word(0x1000 + 52, 700); word(0x1000 + 48 + 96, 0x12345678);
    }
    void word(uint32_t at, uint32_t v) { smem[at / 4] = v; }
    void partition(unsigned n, uint32_t at, uint32_t hosts, std::vector<std::pair<uint32_t, uint32_t>> items)
    {
        const uint32_t e = smemBytes - 0x1000 + 32 + 48 * n, size = 0xa000;
        word(e, at); word(e + 4, size); word(e + 12, hosts); word(e + 16, 64);
        uint32_t end = 32;
        for (const auto &[item, bytes] : items) { word(at + end, 0xa5a5 | item << 16); word(at + end + 4, bytes); word(at + end + 8, 0); end += 16 + bytes; }
        word(at, 0x54525024); word(at + 4, hosts); word(at + 8, size); word(at + 12, end); word(at + 16, size);
    }
    void slot(unsigned n, unsigned stream, unsigned bank) { smmu[0x800 + 4 * n] = 1u << 31 | stream; smmu[0xc00 + 4 * n] = bank; smmu[0x1000 + 4 * bank] = 0x1f300 | (n + 1); smmu[0x1000 * (128 + bank)] = 0x27; }

    static uint32_t bytes(Place) { return smemBytes; }
    volatile uint8_t *at(Place p) { must(p == Smem); return reinterpret_cast<volatile uint8_t *>(smem.data()); }
    Memory memory(uint32_t n)
    {
        n = (n + 16383) & ~16383u;
        if (n > limit - used) return {};
        const Memory m{ram + used, ramAt + used, n};
        used += n;
        return m;
    }
    void pause(unsigned n) { us += n; must(us < 200000000); tick(); }
    uint64_t now() { return us; }
    void alone(bool on) { must(on ? !held : held == 1); held = on; }
    void mark(const char *what) { marks.push_back(what); }
    // USB 3's controllers may rest (drivers/usb/UsbRest.h): RESTING, a bit for each, and who wants a socket waits for it, or does not get it if STUBBORN.
    unsigned resting = 0, wants = 0;
    bool stubborn = false;
    bool rests(unsigned i) const { return resting >> i & 1; }
    bool awake(unsigned i) { wants |= 1u << i; if (!stubborn) { if (rests(i)) pause(200000); resting &= ~(1u << i); } return !rests(i); }
    void left(unsigned i) { wants &= ~(1u << i); }
    void say(const char *format, ...) __attribute__((format(printf, 2, 3)))
    {
        char t[320];
        va_list v;
        va_start(v, format);
        const int n = vsnprintf(t, sizeof(t), format, v);
        va_end(v);
        must(n > 0 && n < int(sizeof(t)) && t[n - 1] == '\n');
        said += t;
    }
    // GCC, TCSR and the pads belong to both ports; each checks what is its own.
    bool shares(uint32_t at) const { return at == pllVotes || at == pll7 || at == pll8 || at == busVotes || at == pipeVotes || at == tunnelVotes; }
    unsigned whose(uint32_t at) const { return shares(at) ? acting : chip[1].gccMine.count(at) ? 1 : 0; }
    uint32_t get(Place p, uint32_t at)
    {
        switch (p) {
        case Smem: return smem[at / 4];
        case Smmu: return smmu[at];
        case Gcc: if (at == 0x2b0b8 || at == 0x2d0c4 || at == port[0].tunnelGdscr || at == port[1].tunnelGdscr) return 0; return chip[whose(at)].gccRd(at);
        case Tcsr: return at == route ? chip[0].tcsr[at] | chip[1].tcsr[at] : chip[1].tcsrRd(at);
        case Tlmm: return chip[(at >> 12) >= 172].tlmmRd(at);
        case Router0: case Router1: return routerGet(p - Router0, at);
        case UsbPhy: must(at < 0x14000); return at >= 0xa000 ? chip[1].phyRd(at - 0xa000) : chip[0].phyRd(at - 0x1000);
        case Usb0: case Usb1: must(chip[p - Usb0].gcc[port[p - Usb0].usb30Gdscr] >> 31); return usb[p - Usb0][at];
        case DispCc: case Screens: must(screens.get); return screens.get(p == DispCc, at);
        default: must(false);
        }
        return 0;
    }
    void set(Place p, uint32_t at, uint32_t v)
    {
        ++writes;
        switch (p) {
        case Smmu:
            if (at >= 0x80000 && (at & 0xfff) == 0x58) { smmu[at] &= ~v; return; }     // a fault is cleared by a one
            must(held);
            // An entry is taken away only when nobody's ring is on any more: the router would read into nothing.
            if (at >= 0x800 && at < 0xc00 && smmu[at] >> 31 && !(v >> 31))
                for (unsigned i = 0; i < 2; ++i) if ((smmu[at] & 0x7fff) == port[i].stream) must(!(chip[i].rtr[nhi + 0x19800] >> 31) && !(chip[i].rtr[nhi + 0x29800] >> 31));
            smmu[at] = v;
            return;
        case Gcc:
            chip[whose(at)].gccWr(at, v);
            if (shares(at)) for (const uint32_t w : {at, pll7, pll8}) chip[!acting].gcc[w] = chip[acting].gcc[w];
            return;
        case Tcsr: if (at == route) { chip[0].tcsr[at] = v & 1; chip[1].tcsr[at] = v & 2; must(v < 4); } else chip[1].tcsrWr(at, v); return;
        case Tlmm: chip[(at >> 12) >= 172].tlmmWr(at, v); return;
        case Router0: case Router1: routerSet(p - Router0, at, v); return;
        // Both PHYs' block beside them is written by whoever starts.
        case UsbPhy: if (at >= 0x12000) { chip[acting].auxWr(0, at - 0x12000, v); return; } at >= 0xa000 ? chip[1].phyWr(at - 0xa000, v) : chip[0].phyWr(at - 0x1000, v); return;
        case UsbAux: chip[1].auxWr(1, at, v); return;
        case DispCc: case Screens: must(screens.set); --writes; screens.set(p == DispCc, at, v); return;
        default: must(false);
        }
    }

    // Where a stream's address leads: by the entry, the bank and its table, as the SMMU does it. Null: refused.
    uint8_t *walk(unsigned stream, uint64_t from)
    {
        int bank = -1;
        for (unsigned i = 0; i < 186; ++i) if (smmu[0x800 + 4 * i] == (1u << 31 | stream)) { must(bank < 0); bank = int(smmu[0xc00 + 4 * i] & 255); }
        if (bank < 0 || smmu[0x1000 * (128 + unsigned(bank))] != 0x27) return nullptr;
        const unsigned b = 0x1000 * (128 + unsigned(bank));
        uint64_t table = (uint64_t(smmu[b + 0x24]) << 32 | smmu[b + 0x20]) & 0xfffffff000;
        for (const unsigned shift : {30u, 21u, 12u}) {
            const uint64_t entry = *reinterpret_cast<uint64_t *>(real(table) + 8 * (from >> shift & 511));
            if ((entry & 3) != 3) return nullptr;
            table = entry & 0xfffffff000;
        }
        return real(table) + (from & 4095);
    }
    uint8_t *real(uint64_t at) { must(at >= ramAt && at < ramAt + sizeof(ram)); return ram + (at - ramAt); }

    uint32_t routerGet(unsigned i, uint32_t at) { return at == nhi + 0x39640 ? chip[i].rtrRd(at) : chip[i].rtrRd(at); }
    void routerSet(unsigned i, uint32_t at, uint32_t v)
    {
        chip[i].rtrWr(at, v);
        if (at == nhi + 0x19800 && v >> 31) got[i] = answered[i] = 0;
        if (at == nhi + 8 && chip[i].rtr[nhi + 0x19800] >> 31) while (got[i] != v >> 16) serve(i);
    }
    static uint8_t usb4Pll() { for (const Value &v : plls) if (v.at == 0x140) return v.value; must(false); return 0; }
    // What comes back: a descriptor's packet of kind PDF.
    void give(unsigned i, unsigned pdf, const std::vector<uint32_t> &words)
    {
        using namespace x1e_usb4;
        auto &r = chip[i].rtr;
        const uint64_t tell = r[nhi + 0x8000] | uint64_t(r[nhi + 0x8004]) << 32;
        uint8_t *d = walk(port[i].stream, tell + 16 * answered[i]);
        must(d && !(d[10] & 0x20));
        answered[i] = (answered[i] + 1) % 16;
        uint64_t from = 0;
        memcpy(&from, d, 8);
        uint8_t *to = walk(port[i].stream, from);
        const unsigned n = 4 * unsigned(words.size());
        for (unsigned k = 0; k < words.size(); ++k) writeBE(to + 4 * k, words[k]);
        writeBE(to + n, crc32c(to, n));
        d[8] = uint8_t(n + 4);
        d[9] = uint8_t(pdf << 4 | (n + 4) >> 8);
        d[10] = 0x20;
    }
    uint32_t root(unsigned i, unsigned space, unsigned adapter, unsigned at)
    {
        auto &r = chip[i].rtr;
        static constexpr uint32_t types[] = {0, 2, 1, 1, 0x100101, 0x200101, 0xe0101};
        uint32_t w = 0;
        if (space == 2) w = at == 0 ? 0x093805c6 : at == 1 ? 1u << 8 | 6u << 14 | 1u << 24 : at == 3 ? place[i] : at == 4 ? 0x20u << 24 : at == 6 ? (odd ? 0 : 1u << 24) : at == 7 ? r[0x801c] : at == 8 ? r[0x8020] : 0;
        else if (!space) w = path[i][adapter << 16 | at];
        else if (at == 2) w = adapter < 7 ? types[adapter] : 0;
        else if (at == 5) w = 8 | 9 << 11;
        else if (at == 4 && (adapter == 2 || adapter == 4)) w = 100u << 20 | 4;
        else if (adapter == 4) w = at == 1 ? 0x39 : at == 0x39 ? 4u << 8 | pcie[i][at] : 0;
        else if (adapter == 2 || adapter == 3) w = at == 1 ? uint32_t(Peer::lane) : at == Peer::lane ? uint32_t(Peer::laneWord) : at == Peer::lane + 1 ? (peer[i] ? peer[i]->cs1(false, adapter - 2) : 7u << 26) : 0;
        if (spoil && questions > spoil && at == 1) w ^= 4;
        return w;
    }
    // One packet of ours: a piece of the configuration is read or written, or we have heard of a plug.
    void serve(unsigned i)
    {
        using namespace x1e_usb4;
        auto &r = chip[i].rtr;
        const uint64_t ask = r[nhi] | uint64_t(r[nhi + 4]) << 32;
        uint8_t *q = walk(port[i].stream, ask + 16 * got[i]);
        got[i] = (got[i] + 1) % 16;
        if (!q) { const unsigned b = 0x1000 * (128 + 111); smmu[b + 0x58] = 2; return; }
        uint64_t from = 0;
        memcpy(&from, q, 8);
        const uint8_t *f = walk(port[i].stream, from);
        const unsigned pdf = q[9] >> 4, bytes = (q[9] & 15u) << 8 | q[8];
        must(f && bytes >= 16 && readBE(f + bytes - 4) == crc32c(f, bytes - 4));
        ++questions;
        if (mute) return;
        Peer *p = peer[i];
        if (p) for (; told[i] < chip[i].commands.size(); ++told[i]) {
            // The lanes are the plug's, and the settings those of what the device speaks.
            auto &y = chip[i].phy;
            if ((chip[i].commands[told[i]] & 255) == 1) must(y[0x10] == (p->turned ? 3 : 2) && y[0x3140] == (p->old ? 0x54 : usb4Pll()) && y[0x38b0] == (p->old ? 0x1f : 0x0f) && (y[0x4250] == 0x57 && y[0x5254] == 0x27) == p->old);
            p->heard(chip[i].commands[told[i]]);
        }
        const uint32_t route = readBE(f + 4), attr = readBE(f + 8), offset = attr & 0x1fff, words = attr >> 13 & 63, adapter = attr >> 19 & 63, space = attr >> 25 & 3;
        must(!readBE(f));
        if (pdf == 3) { must(p && !route && attr == (0x80000000 | 2u << 8 | 7)); ++p->acks; p->events = 0; return; }
        // It says that something came until it was heard: once before an answer, once when nobody has asked.
        if (p && p->events) give(i, 5, {0, 0, 2});
        if (route && (!p || !p->up || p->lost || p->silent)) return;
        if (route) { must(route == 2); p->route = route; }
        // The adapter in the address of an answer of the router itself is the one by which it was reached.
        std::vector<uint32_t> back = {0x80000000, route, route && space == 2 && !adapter ? attr | p->first << 19 : attr};
        must(pdf == 1 || pdf == 2);
        for (unsigned k = 0; k < words; ++k) {
            if (pdf == 1) back.push_back(route ? p->get(space, adapter, offset + k) : root(i, space, adapter, offset + k));
            else {
                const uint32_t v = readBE(f + 12 + 4 * k);
                if (route) p->set(space, adapter, offset + k, v);
                else if (space == 2) { must(offset + k == 3 && v == 1u << 31); place[i] = v; }
                else if (!space) { must((adapter == 2 || adapter == 4) && (offset + k == 16 || offset + k == 17)); path[i][adapter << 16 | (offset + k)] = v; }
                else if (adapter == 4) { must(offset + k == 0x39 && (v & 0x7fffffff) == 4u << 8); pcie[i][0x39] = v & 1u << 31; }
                else { must(p && (adapter == 2 || adapter == 3) && offset + k == Peer::lane + 1); p->wish(false, adapter - 2, v); }
            }
        }
        give(i, pdf, back);
    }
    bool has(const char *what) const { return said.find(what) != std::string::npos; }
};

static inline unsigned count(const std::map<uint32_t, uint32_t> &smmu) { unsigned n = 0; for (const auto &[at, v] : smmu) n += at >= 0x800 && at < 0xc00 && v >> 31; return n; }
