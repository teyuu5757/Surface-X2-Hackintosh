// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// How much the links to the disk and the Wi-Fi card rest (platform/LinkSleep.h), on a stand-in for both ports that knows the few places that may be read, in pages that were opened after their
// word had gone to the disk. It has nothing to write with: a write in LinkSleep.h does not compile.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "../../platform/LinkSleep.h"
using surface6::LinkSleep;
using L = LinkSleep;

struct Board {
    unsigned port = 0;
    std::string file;
    bool broken = false, there = true;
    std::vector<std::string> words;
    std::set<unsigned> open_;
    uint64_t now = 0;
    unsigned reads = 0, looks = 0, farReads = 0, offAfter = ~0u, leaveAfter = ~0u, noPage = ~0u, lastFar = 0;
    uint64_t lastFarAt = 0;
    std::vector<unsigned> gaps;
    std::map<unsigned, uint32_t> clocks, bus, near, far;
    uint32_t votes = 0x001fffff, state = 0x100;
    bool otherRoute = false;
    unsigned shares[4][2] = {{0x14, 90}, {0x11, 8}, {0xd, 1}, {0x13, 1}};
    explicit Board(unsigned p) : port(p)
    {
        clocks = {{4, 0x80000000}, {8, 0x10000}};
        for (unsigned i = 0; i < L::places[p].clocks; ++i) (L::places[p].clock[i].page == L::Bus ? bus : clocks)[L::places[p].clock[i].at] = 1;
        for (auto *c : {&near, &far}) {
            *c = {{0, 0x012317cb}, {4, 1u << 20}, {0x34, 0x40}, {0x40, 0x7001}, {0x70, 0x10}, {0x18, 0x00010100}, {0x80, 0x30430142}, {0x100, 0x14820001}, {0x148, 0x1c810003}, {0x1c8, 0x0001001e}, {0x1cc, 0x1f}, {0x1d0, 0x0000000f}, {0x1d4, 0x28}};
        }
    }
    bool open(unsigned page, uint64_t at)
    {
        assert(page < L::Pages && at == L::places[port].at[page] && !open_.count(page));
        // Its word is on the disk, and it is the last one.
        assert(!words.empty() && words.back() == std::string(L::places[port].name) + char('0' + page));
        if (page == noPage) return false;
        open_.insert(page);
        return true;
    }
    uint32_t get(unsigned page, unsigned at)
    {
        ++reads;
        assert(open_.count(page) && !(at & 3) && at < L::bytes);
        if (page >= L::Port && at >= 0x100) assert(words.back() == std::string(L::places[port].name) + char('0' + page) + 'x');
        switch (page) {
        case L::Clocks: if (looks >= offAfter && at == 4) return 0; assert(clocks.count(at)); return clocks[at];
        case L::Bus: assert(bus.count(at)); return bus[at];
        case L::Votes: assert(at == 0x30); return votes;
        case L::Wrapper: {
            const uint64_t base = otherRoute ? 0x78000000 : L::places[port].at[L::Port];
            if (at == 0x350 || at == 0x380) return uint32_t(base);
            if (at == 0x354 || at == 0x384) return uint32_t(base >> 32);
            assert(at == 0x1b0);
            if (!gaps.size()) return state;
            unsigned n = looks++ % 100, i = 0;
            while (n >= shares[i][1]) n -= shares[i++][1];
            return state | shares[i][0];
        }
        case L::Port: assert(near.count(at) && gaps.empty()); return near[at];
        case L::Device: assert(far.count(at) && gaps.empty()); ++farReads; lastFarAt = now; return far[at];
        }
        abort();
    }
    bool note(const char *w) { if (broken) return false; assert(strlen(w) <= L::letters); words.push_back(w); file = w; file.resize(8, ' '); return true; }
    bool recall(char (&w)[L::letters + 1]) { if (file.empty()) return false; strcpy(w, file.c_str()); return true; }
    void rest(unsigned ms) { assert(ms); if (ms <= 9) { if (gaps.empty()) assert(now >= lastFarAt + 1000000); gaps.push_back(ms); } now += ms * 1000; }
    uint64_t us() { return now; }
    bool leave() { return looks >= leaveAfter; }
};
static std::string said(const L &l) { char t[L::room]; const int n = l.say(snprintf, t, sizeof(t)); assert(n > 0 && unsigned(n) < sizeof(t)); return t; }

int main()
{
    L fresh{};
    assert(said(fresh) == "v=1 port=disk why=not-asked seen=0 looks=0 ms=0 near=0,0,0,0,0 far=0,0,0,0,0 states=");
    for (unsigned p = 0; p < L::ports; ++p) {
        {
            Board b(p); L l{};
            assert(l.run(b, p) == L::Fine && l.taken == 4000 && b.looks == 4000);
            assert(l.count[0x14] == 3600 && l.count[0x11] == 320 && l.count[0xd] == 40 && l.count[0x13] == 40);
            const std::string t = said(l);
            assert(t.find(p ? "port=radio why=fine" : "port=disk why=fine") != std::string::npos && t.find("near=30430142,1,1f,f,28 far=30430142,1,1f,f,28") != std::string::npos);
            assert(t.find(" states=d:40,11:320,13:40,14:3600") != std::string::npos);
            assert(b.words.size() == 9 && b.words.back() == "fine");
            // Some twenty seconds, 1 to 9 ms apart, and in no step with anything: for no period up to 200 ms do the looks fall together.
            assert(b.now > 19000000 && b.now < 23000000);
            std::map<unsigned, unsigned> each;
            for (const unsigned g : b.gaps) ++each[g];
            assert(each.size() == 9);
            for (const auto &e : each) assert(e.second > 350 && e.second < 540);
            for (unsigned period = 2; period <= 200; ++period) {
                std::vector<unsigned> at(period);
                unsigned ms = 0;
                for (const unsigned g : b.gaps) ++at[(ms += g) % period];
                for (const unsigned n : at) assert(n < 4000 / period * 2 + 20);
            }
            // What was found stays, and is no register's business; asked again it begins anew.
            const unsigned reads = b.reads;
            (void)said(l);
            assert(b.reads == reads);
            Board again(p); again.file = "fine    ";
            assert(l.run(again, p) == L::Fine && l.taken == 4000);
        }
        {   // The last time did not come to its end: not again, and nothing is read.
            Board b(p); b.file = "disk3   "; L l{};
            assert(l.run(b, p) == L::Trail && !b.reads && b.file == "disk3   " && said(l).find("why=last-reading-did-not-end") != std::string::npos);
        }
        { Board b(p); b.broken = true; L l{}; assert(l.run(b, p) == L::NotSaid && !b.reads); }
        for (unsigned page = 0; page < L::Pages; ++page) { Board b(p); b.noPage = page; L l{}; assert(l.run(b, p) == L::NoMapping && !l.taken); }
        // No power, a sequencer that has not ended, a clock that stands still: the wrapper is not touched.
        for (unsigned k = 0; k < 2 + L::places[p].clocks; ++k) {
            Board b(p); L l{};
            if (k == 0) b.clocks[4] = 0;
            else if (k == 1) b.clocks[8] = 0;
            else { const auto &c = L::places[p].clock[k - 2]; (c.page == L::Bus ? b.bus : b.clocks)[c.at] = 0x80000001; }
            assert(l.run(b, p) == L::ClocksOff && !b.open_.count(L::Wrapper) && !b.open_.count(L::Port) && b.file == "fine    ");
        }
        // One that switches itself off while nobody needs it counts as running if it was asked for, and only then.
        for (unsigned k = 0; k < L::places[p].clocks; ++k) for (const bool voted : {true, false}) {
            const auto &c = L::places[p].clock[k];
            if (!c.vote) continue;
            Board b(p); L l{};
            (c.page == L::Bus ? b.bus : b.clocks)[c.at] = 0x80000003;
            if (!voted) b.votes &= ~(1u << c.vote);
            assert(l.run(b, p) == (voted ? L::Fine : L::ClocksOff));
        }
        { Board b(p); b.offAfter = 1234; L l{}; assert(l.run(b, p) == L::ClocksOff && l.taken == 1234 && b.looks == 1234); }
        { Board b(p); b.leaveAfter = 77; L l{}; assert(l.run(b, p) == L::Stopped && l.taken == 77 && b.file == "fine    "); }
        { Board b(p); b.otherRoute = true; L l{}; assert(l.run(b, p) == L::OtherRoute && !b.open_.count(L::Port)); }
        { Board b(p); b.state = 0; L l{}; assert(l.run(b, p) == L::NoPort && !b.open_.count(L::Port)); }
        // A link that is down, in training, without width or speed, a port that is none, other buses: the device is not touched.
        for (const uint32_t link : {0x10430142u, 0x38430142u, 0x30030142u, 0x30400142u, 0u}) { Board b(p); b.near[0x80] = link; L l{}; assert(l.run(b, p) == L::NoLink && !b.open_.count(L::Device) && !b.looks && l.seen == link); }
        for (const uint32_t buses : {0u, 0x00010200u, 0x00010101u, 0x00000100u}) { Board b(p); b.near[0x18] = buses; L l{}; assert(l.run(b, p) == L::OtherRoute && !b.open_.count(L::Device)); }
        { Board b(p); b.near[0] = ~0u; L l{}; assert(l.run(b, p) == L::NoPort && !b.open_.count(L::Device)); }
        {   // A device that does not answer, one without the substates, and lists that go round.
            Board b(p); b.far = {{0, 0xffffffff}}; L l{}; assert(l.run(b, p) == L::Fine && b.farReads == 1 && !l.end[1].has && l.end[0].has);
            Board c(p); c.far[0x148] = 0x10010003; L m{}; assert(m.run(c, p) == L::Fine && !m.end[1].has && m.end[1].link == 0x30430142);
            Board d(p); d.far[0x70] = 0x4005; L o{}; assert(o.run(d, p) == L::Fine && !o.end[1].link);
        }
    }
    // The line has room for everything that can be in it.
    L full{};
    for (unsigned &n : full.count) n = 4000;
    full.why = L::Trail; full.seen = ~0u; full.taken = 4000; full.took = ~0ull;
    for (auto &e : full.end) e = {~0u, ~0u, ~0u, ~0u, true};
    assert(said(full).size() < L::room - 1);
    puts("the links' rest: read only, each page after its word, never with a clock off: ok");
}
