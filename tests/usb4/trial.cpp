// SPDX-License-Identifier: MIT
// What the driver does when it is asked (drivers/usb4/Usb4Trial.h), on a model of the whole machine: both ports, the USB 3 controllers, the shared
// memory, the pads, and a router that finds the questions in the memory only by the SMMU's tables and answers them.
#include <stdarg.h>
#include "Chip.h"
#include "../../drivers/usb4/Usb4Trial.h"

struct Machine {
    enum Place : unsigned { Smem, Smmu, Tlmm, Gcc, Router0, Router1, UsbPhy, UsbAux, Tcsr, Usb0, Usb1 };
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
    void pause(unsigned n) { us += n; must(us < 200000000); }
    uint64_t now() { return us; }
    void alone(bool on) { must(on ? !held : held == 1); held = on; }
    void mark(const char *what) { marks.push_back(what); }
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
    // One question: read a piece of the configuration.
    void serve(unsigned i)
    {
        using namespace x1e_usb4;
        auto &r = chip[i].rtr;
        const uint64_t ask = r[nhi] | uint64_t(r[nhi + 4]) << 32, tell = r[nhi + 0x8000] | uint64_t(r[nhi + 0x8004]) << 32;
        uint8_t *q = walk(port[i].stream, ask + 16 * got[i]);
        got[i] = (got[i] + 1) % 16;
        if (!q) { const unsigned b = 0x1000 * (128 + 111); smmu[b + 0x58] = 2; return; }
        uint64_t from = 0;
        memcpy(&from, q, 8);
        const uint8_t *f = walk(port[i].stream, from);
        must(f && readBE(f + 12) == crc32c(f, 12));
        ++questions;
        if (mute) return;
        const uint32_t attr = readBE(f + 8), offset = attr & 0x1fff, words = attr >> 13 & 63, adapter = attr >> 19 & 63, space = attr >> 25 & 3;
        uint8_t *d = walk(port[i].stream, tell + 16 * answered[i]);
        must(d && !(d[10] & 0x20));
        answered[i] = (answered[i] + 1) % 16;
        memcpy(&from, d, 8);
        uint8_t *to = walk(port[i].stream, from);
        writeBE(to, 0x80000000);
        writeBE(to + 4, 0);
        writeBE(to + 8, attr);
        static constexpr uint32_t types[] = {0, 2, 1, 1, 0x100101, 0x200101, 0xe0101};
        for (unsigned k = 0; k < words; ++k) {
            uint32_t w = 0;
            const unsigned at = offset + k;
            if (space == 2) w = at == 0 ? 0x093805c6 : at == 1 ? 1u << 8 | 6u << 14 | 1u << 24 : at == 4 ? 0x20u << 24 : at == 6 ? (odd ? 0 : 1u << 24) : at == 7 ? r[0x801c] : at == 8 ? r[0x8020] : 0;
            else if (at == 2) w = adapter < 7 ? types[adapter] : 0;
            else if (at == 5) w = 8 | 9 << 11;
            if (spoil && questions > spoil && at == 1) w ^= 4;
            writeBE(to + 12 + 4 * k, w);
        }
        writeBE(to + 12 + 4 * words, crc32c(to, 12 + 4 * words));
        const unsigned n = 16 + 4 * words;
        d[8] = uint8_t(n);
        d[9] = uint8_t(0x10 | n >> 8);
        d[10] = 0x20;
    }
    bool has(const char *what) const { return said.find(what) != std::string::npos; }
};

static unsigned count(const std::map<uint32_t, uint32_t> &smmu) { unsigned n = 0; for (const auto &[at, v] : smmu) n += at >= 0x800 && at < 0xc00 && v >> 31; return n; }

int main()
{
    // Looking changes nothing, with and without power, and says neither the chip's number nor anything too long.
    for (unsigned dark = 0; dark < 4; ++dark) {
        auto m = std::make_unique<Machine>();
        if (dark == 1) m->chip[0].gcc[port[0].usb30Gdscr] = 0;
        if (dark == 2) m->chip[1].gcc[port[1].usb3Aux] = 0;
        if (dark == 3) m->chip[1].tcsr[port[1].clkref] = 0;
        auto t = std::make_unique<Trial<Machine>>(*m);
        t->look();
        must(!m->writes && !m->used && m->marks.empty() && m->said.size() < 6000);
        must(m->has("chip form=19 kind=700") && !m->has("12345678") && m->has("soccp: partition of 40960 bytes, link 32/16384/16384"));
        must(m->has("port=0 phy not looked at") == (dark == 1) && m->has("port=1 phy not looked at") == (dark > 1) && m->has("port=0 USB 3 cannot be asked") == (dark == 1));
    }
    for (unsigned i = 0; i < ports; ++i) {
        asked = &port[i];
        const auto f = program(port[i]);
        auto go = [&](Machine &m, Trial<Machine> &t) { m.acting = i; return t.attempt(i, f.data(), uint32_t(f.size()), sum); };
        {   // Twice: it answers, and all is as before, but for the bank's registers, which nobody reads while it is off.
            auto m = std::make_unique<Machine>();
            const Chip was = m->chip[i];
            const auto other = m->chip[!i].phy;
            auto t = std::make_unique<Trial<Machine>>(*m);
            for (unsigned again = 0; again < 2; ++again) {
                m->said.clear();
                m->marks.clear();
                if (!go(*m, *t)) { fputs(m->said.c_str(), stderr); abort(); }
                must(m->has("maker=05c6 product=0938") && m->has("adapters=6") && m->has("adapter=5 type=200101") && m->has("wrong=0") && m->has(", good"));
                must(m->said.size() < 4500 && m->marks.size() == 20 && m->marks[13] == "stream" && m->marks.back() == "off");
                must(count(m->smmu) == 2 && !m->held && m->used == 32768 && m->smmu[0x1000 + 4 * 111] == 0x20000);
                same(was.phy, m->chip[i].phy, {0x10c}, "phy");
                same(was.tlmm, m->chip[i].tlmm, {}, "pads");
                must(m->chip[!i].phy == other && !m->chip[i].tcsr[route]);
            }
            must(m->questions > 4000);
        }
        // Refused, with nothing written.
        auto refused = [&](const char *why, auto change) {
            auto m = std::make_unique<Machine>();
            change(*m);
            auto t = std::make_unique<Trial<Machine>>(*m);
            must(!go(*m, *t) && !m->writes && m->marks.size() < 2);
            if (!m->has(why)) { fputs(m->said.c_str(), stderr); abort(); }
        };
        refused("something is plugged in", [&](Machine &m) { m.usb[i][0x430] |= 1; });
        refused("something is plugged in", [&](Machine &m) { m.usb[i][0x440] |= 1; });
        refused("cannot be asked", [&](Machine &m) { m.chip[i].gcc[port[i].usb30Gdscr] = 0; });
        refused("cannot be asked", [&](Machine &m) { m.usb[i][0] = UINT32_MAX; });
        refused("the chip's number", [&](Machine &m) { m.word(0x1000 + 48 + 96, 0); });
        refused("no memory", [&](Machine &m) { m.limit = 16384; });
        // It goes wrong on the way: said, and everything given back.
        auto bad = [&](const char *why, auto change) {
            auto m = std::make_unique<Machine>();
            change(*m);
            const Chip was = m->chip[i];
            const unsigned slots = count(m->smmu);
            auto t = std::make_unique<Trial<Machine>>(*m);
            must(!go(*m, *t) && m->has("not good") && m->marks.back() == "off" && count(m->smmu) == slots && !m->held);
            if (!m->has(why)) { fputs(m->said.c_str(), stderr); abort(); }
            same(was.phy, m->chip[i].phy, {0x10c}, "phy");
        };
        bad("stream=1", [&](Machine &m) { m.slot(9, port[i].stream, 80); });                                // the firmware has the stream
        bad("refused: 1", [&](Machine &m) { m.smmu[0x24] = 1; });                                          // another SMMU than the one we know
        bad("no answer", [&](Machine &m) { m.mute = true; });
        bad("wrong=8", [&](Machine &m) { m.spoil = 100; });
        bad("adapters do not fit", [&](Machine &m) { m.odd = true; });
        bad("adapter=6 00000000 000e0101", [&](Machine &m) { m.odd = true; });
        bad("at=\"microcontroller\"", [&](Machine &m) { m.chip[i].fault = "microcontroller"; });
    }
    for (unsigned i = 0; i < ports; ++i) {
        // The PHY goes with the plug, but never under a device on the fast side, nor without power.
        auto m = std::make_unique<Machine>();
        m->acting = i;
        auto &phy = m->chip[i].phy;
        auto t = std::make_unique<Trial<Machine>>(*m);
        t->follow();                                                    // nothing is known yet
        auto &l = t->plugged_;
        l.ucsi.step = x1e_batt::UcsiSession::Idle;
        l.ucsi.numConn = 2;
        t->asked = 2;
        auto plug = [&](bool there, bool over) { l.state[i][0] = there ? 1u << 19 : 0; l.state[i][2] = over ? 1u << 22 : 0; m->us += 50000; t->follow(); };
        plug(true, false);
        must(phy[0x10] == 2);
        plug(false, false); plug(true, true);
        must(phy[0x10] == 3 && m->has("turned=1 rc=1"));
        plug(false, true);
        must(phy[0x10] == 3);                                           // it stays until the next plug
        const auto before = m->writes;
        plug(true, true); plug(true, true);
        must(m->writes == before);
        plug(false, true); m->usb[i][0x440] |= 1; plug(true, true);         // the firmware or we had it right already
        must(m->writes == before && !m->has("rc=-11"));
        plug(false, true); plug(true, false);
        must(phy[0x10] == 3 && m->writes == before && m->has("rc=-11"));
        plug(false, false); m->usb[i][0x440] &= ~1u; m->chip[i].gcc[port[i].phyGdscr] = 0; plug(true, false);
        must(phy[0x10] == 3 && m->writes == before && m->has("rc=-10"));
        m->chip[i].gcc[port[i].phyGdscr] = 1u << 31; plug(false, false); plug(true, false);
        must(phy[0x10] == 2 && t->turn(2, true) == -10);
    }
    printf("usb4 trial: looks, 4 tries, 12 refusals, 14 failures\n");
}
