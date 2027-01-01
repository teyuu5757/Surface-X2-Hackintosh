// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The chip's energy counters (platform/EnergyMeter.h) over a stand-in that knows every place that may be read, and ends the test at any other. It has no way to write: a
// line in the meter that wanted one would not compile.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "../../platform/EnergyMeter.h"
using M = surface6::EnergyMeter;

struct Chip {
    uint32_t config[3] = {0xa0b03, 14u << 16 | 0x300, 0xff}, node[M::count]{};
    uint64_t clock = 1000000;
    bool isOpen[M::Blocks]{}, opens = true;
    unsigned reads = 0, notes = 0, notesLeft = 1000, closed = 0;
    std::vector<uint64_t> said;
    bool open(unsigned b) { assert(b < M::Blocks && !isOpen[b]); return opens && (isOpen[b] = true); }
    void close() { isOpen[0] = isOpen[1] = false; ++closed; }
    std::string disk;                   // the last word; empty: there is no such file
    bool note(const char *w)
    {
        assert(strlen(w) && strlen(w) <= M::letters);
        ++notes;
        if (!notesLeft) return false;
        --notesLeft;
        disk = w;
        disk.resize(M::letters, ' ');
        if (!strncmp(w, "ef3", 3)) said.push_back(strtoull(w, nullptr, 16));
        return true;
    }
    bool recall(char (&w)[M::letters + 1]) { if (disk.empty()) return false; memcpy(w, disk.c_str(), M::letters + 1); return true; }
    uint64_t us() { return clock; }
    uint32_t get(unsigned b, uint32_t at)
    {
        assert(b < M::Blocks && isOpen[b] && at % 4 == 0 && at < M::bytes);
        ++reads;
        last = M::places[b] + at;
        if (b == M::Config) { assert(at == 0 || at == 4 || at == 0x20); return config[at == 0x20 ? 2 : at / 4]; }
        for (unsigned i = 0; i < M::count; ++i) if (M::domains[i].at == at) return node[i];
        assert(!"a place that nobody has named");
        return 0;
    }
    uint64_t last = 0;
    // WATTS of a part for so many microseconds.
    void run(unsigned i, double watts, uint64_t us) { node[i] += uint32_t(watts * double(us) / 1e6 * (1u << (config[1] >> 16 & 15)) + .5); }
};
static std::string say(const M &m) { char t[M::room]; const int n = m.print(t, sizeof(t)); assert(n == int(strlen(t)) && n < int(sizeof(t)) - 1); return t; }
static bool has(const std::string &s, const char *what) { return (" " + s + " ").find(" " + std::string(what) + " ") != std::string::npos; }

int main()
{
    {   // Off: nothing is read, whoever asks.
        Chip c; M m{};
        m.look(c);
        assert(!c.reads && !c.notes && say(m) == "v=1 on=0 why=0");
    }
    {   // The first time: each place is on the disk before it is read, the chip's own first, and none twice. The limits' block is never among them.
        struct Careful : Chip { uint32_t get(unsigned b, uint32_t at) { const auto v = Chip::get(b, at); assert(said.size() == reads && said.back() == last); return v; } } c;
        M m{};
        assert(m.turn(c, true, true) == M::Done && m.on && m.unit == 14 && c.reads == 3 + M::count && c.said.size() == c.reads);
        assert(c.said[0] == 0x0ef3b000 && c.said[1] == 0x0ef3b004 && c.said[2] == 0x0ef3b020 && c.said[3] == 0x0ef3e000 && c.said[4] == 0x0ef3e040);
        for (auto a : c.said) assert(a < 0x0ef3d000 || a >= 0x0ef3e000);
        assert(m.turn(c, true, true) == M::Done && c.reads == 3 + M::count);              // on already
        assert(has(say(m), "ms=0") && say(m).find("soc=") == std::string::npos && say(m).find("still=") == std::string::npos);
        assert(c.disk == "fine 1  " && m.turn(c, false, false) == M::NotAllowed && m.on);
        assert(m.turn(c, false, true) == M::Done && !m.on && c.closed == 1 && say(m) == "v=1 on=0 why=0");
    }
    for (unsigned left = 0; left < 3 + M::count; ++left) {          // what cannot be written down is not read
        Chip c; M m{};
        c.notesLeft = left;
        assert(m.turn(c, true, true) == M::Failed && m.why == M::NotSaid && c.reads == left && !c.isOpen[0] && !c.isOpen[1]);
        m.look(c);
        assert(c.reads == left);
        c.notesLeft = 1000;                                         // and nobody else may go on where root has not come through
        assert(m.turn(c, true, false) == M::NotAllowed && c.reads == left);
    }
    {   // Everybody else: only behind the mark, which is away while the places are read, and with one word on the disk instead of one for each.
        for (const char *word : {"", "ef3e000 ", "again   ", "none    ", "fine 2  ", "fine    ", "fine 12 ", "idle    "}) {
            Chip c; M m{};
            c.disk = word;
            assert(m.turn(c, true, false) == M::NotAllowed && !c.reads && !c.notes && !m.on && !c.isOpen[0]);
        }
        struct Watched : Chip { uint32_t get(unsigned b, uint32_t at) { assert(disk == "again   "); return Chip::get(b, at); } } w;
        M m{};
        w.disk = "fine 1  ";
        assert(m.turn(w, true, false) == M::Done && m.on && w.reads == 3 + M::count && w.notes == 2 && w.disk == "fine 1  ");
        assert(m.turn(w, true, false) == M::Done && w.reads == 3 + M::count);
        Chip c; M n{};                                              // the disk does not take the mark away: nothing is read
        c.disk = "fine 1  ";
        c.notesLeft = 0;
        assert(n.turn(c, true, false) == M::Failed && n.why == M::NotSaid && !c.reads);
        Chip d; M o{};                                              // the places have nothing any more: said once, and nobody but root tries again
        d.disk = "fine 1  ";
        d.config[0] = d.config[1] = 0;
        assert(o.turn(d, true, false) == M::Failed && d.disk == "none    " && o.turn(d, true, false) == M::NotAllowed && d.reads == 3);
    }
    {   // No window, an empty block and a closed one: the counters are left alone.
        Chip c; M m{};
        c.opens = false;
        assert(m.turn(c, true, true) == M::Failed && m.why == M::NoWindow && !c.reads);
        for (uint32_t v : {0u, ~0u}) {
            Chip d; M n{};
            d.config[0] = d.config[1] = d.config[2] = v;
            assert(n.turn(d, true, true) == M::Failed && n.why == M::NoUnit && d.reads == 3 && !d.isOpen[0]);
        }
    }
    for (unsigned unit : {0u, 10u, 14u, 15u}) {                     // watts by the unit that the register names
        Chip c; M m{};
        c.config[1] = unit << 16;
        for (auto &n : c.node) n = 0xfffffff0u;                     // and every counter begins anew on the way
        assert(m.turn(c, true, true) == M::Done);
        c.run(0, 12, 10000000); c.run(2, 3, 10000000);
        c.clock += 10000000;
        m.look(c);
        const auto s = say(m);
        assert(has(s, "ms=10000") && has(s, "soc=12000") && has(s, "dram=3000") && s.find(" sys=") == std::string::npos);
        assert(has(s, "still=sys,cl0,cl1,cl2,gpu,nsp,mmcx,infra,wlan,mdm,dgpu,usb1,usb2,usb3") && s.find("odd=") == std::string::npos);
        // Less than a second later: the same answer, and nothing is read. A clock that stands still or goes back gives none either.
        const auto reads = c.reads;
        for (int64_t step : {0, 999999, -5000000}) { const auto was = c.clock; c.clock = uint64_t(int64_t(was) + step); m.look(c); assert(say(m) == s && c.reads == reads); c.clock = was; }
        // A part that has moved once and rests now has 0 milliwatts, and is not among those that never moved.
        c.clock += 1000000;
        c.run(0, 5, 1000000);
        m.look(c);
        assert(has(say(m), "soc=5000") && has(say(m), "dram=0"));
        // After a long pause a look is a first one again.
        c.clock += 61000000;
        c.run(0, 5, 61000000);
        m.look(c);
        assert(has(say(m), "ms=0") && say(m).find("soc=") == std::string::npos);
        c.clock += 2000000;
        c.run(0, 7, 2000000);
        m.look(c);
        assert(has(say(m), "soc=7000"));
    }
    {   // The counters begin at 0 again, after a sleep: no figure for this time, and right ones afterwards.
        Chip c; M m{};
        for (auto &n : c.node) n = 1000000000;
        assert(m.turn(c, true, true) == M::Done);
        c.clock += 5000000;
        for (auto &n : c.node) n = 0;
        m.look(c);
        assert(say(m).find("soc=") == std::string::npos && say(m).find(" odd=soc,sys,") != std::string::npos);
        c.clock += 5000000;
        c.run(0, 9, 5000000);
        m.look(c);
        assert(has(say(m), "soc=9000") && say(m).find("odd=") == std::string::npos);
    }
    {   // The longest line fits.
        Chip c; M m{};
        for (auto &n : c.node) n = 0xf0000000u;
        c.config[0] = c.config[1] = c.config[2] = 0xfffffffe;
        c.clock = 1ull << 60;
        assert(m.turn(c, true, true) == M::Done);
        c.clock += 59999999;
        for (unsigned i = 0; i < M::count; ++i) c.run(i, 2000, 1000000);
        m.look(c);
        const auto s = say(m);
        assert(s.size() < M::room - 100 && s.find(" usb3=") != std::string::npos);
        char few[40];
        assert(m.print(few, sizeof(few)) == 39 && strlen(few) == 39);
        printf("ok: %s\n", s.c_str());
    }
}
