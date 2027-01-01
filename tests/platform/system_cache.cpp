// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The system cache in one place (platform/SystemCache.h) on a model of its registers: twelve banks, and everybody who asks at the same moment.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
#include <vector>
#include "../../drivers/audio/CacheShare.h"
using surface6::CacheAsk;

struct Model {
    std::map<uint32_t, uint32_t> r;
    std::mutex big, one;
    std::vector<std::pair<uint32_t, uint32_t>> wrote;
    int slow = 0;                       // how often a change says that it is not through yet
    bool opens = true, sticks = false, threads = false;
    Model() { r[0x64000] = 0x06010000; r[0x6400c] = 0xc04004c9; for (unsigned n = 0; n < 33; ++n) r[4096 * n + 4] = 2; }
    bool open() { return opens; }
    void lock() { big.lock(); }
    void unlock() { big.unlock(); }
    void pause() { if (slow) --slow; }
    void rest() { if (threads) std::this_thread::yield(); }
    uint32_t get(unsigned window, uint32_t at)
    {
        rest();
        std::lock_guard<std::mutex> g(one);
        uint32_t v = r.count(at) ? r[at] : 0;
        if ((at & 4095) == 4 && at < 33 * 4096) { assert(window != 0); if (slow || sticks) v &= ~16u; }          // the state is never read in a bank
        return v;
    }
    void set(unsigned window, uint32_t at, uint32_t v)
    {
        rest();
        std::lock_guard<std::mutex> g(one);
        assert(window == 1);                                                                                       // only the window for all banks is written
        wrote.push_back({at, v});
        r[at] = v;
        const unsigned n = at / 4096;
        if (n < 33 && !(at & 4095) && v & 1) r[at + 4] = 16 | (v >> 1 & 1 ? 1 : 2);                                // on or off, and through
        if (n < 33 && (at & 4095) == 8) r[at - 4] &= ~16u;
    }
};
using Cache = surface6::SystemCache<Model>;
// As the kernel has it: memory of zeros, and no constructor.
static Cache &zeroed() { auto *p = static_cast<Cache *>(calloc(1, sizeof(Cache))); return *p; }
static CacheAsk ask(Cache &c, Model &m, unsigned what, unsigned number) { CacheAsk a; memset(&a, 0xa5, sizeof a); a.what = what; a.number = number; a.next = nullptr; c.ask(m, a); return a; }

int main()
{
    using A = CacheAsk;
    {   // The processors' share, as the Surface has it after its start, and every register in Linux's order.
        Model m; auto &c = zeroed(); m.r[0x42040] = 0x00401040;
        auto a = ask(c, m, A::Look, 1);
        assert(!a.why && !a.size && a.state == 2 && m.wrote.empty() && c.banks == 12);
        assert(ask(c, m, A::On, 1).why == A::NotSetUp && m.wrote.empty());
        a = ask(c, m, A::SetUp, 1);
        assert(!a.why && a.size == 0x2800 && a.state == 2);
        const std::vector<std::pair<uint32_t, uint32_t>> table = {{0x41040, 0}, {0x41048, 0xfff}, {0x41050, 0x1000}};
        assert(m.wrote.size() == 14 && std::equal(table.begin(), table.end(), m.wrote.begin()) && m.wrote.back() == std::make_pair(0x41054u, 0x2800u) && m.r[0x42040] == 0x00401042);
        m.wrote.clear(); m.slow = 7;
        a = ask(c, m, A::On, 1);
        assert(!a.why && a.state == 1 && m.wrote == (std::vector<std::pair<uint32_t, uint32_t>>{{0x1000, 3}, {0x1000, 2}, {0x1008, 1}}));
        // Once more changes nothing, and it never goes off again.
        m.wrote.clear();
        assert(!ask(c, m, A::On, 1).why && !ask(c, m, A::SetUp, 1).why && ask(c, m, A::Off, 1).why == A::StaysOn && ask(c, m, A::Look, 1).state == 1 && m.wrote.empty());
    }
    {   // The sound's and the GPU's as their drivers have written them until now.
        Model m; auto &c = zeroed();
        const struct { unsigned number; uint32_t v[4]; } was[] = {{12, {0x7ff, 0, 0x7100, 0x1d55}}, {6, {0, 0xfff, 0x1100, 0x555}}, {22, {0, 0xfff, 0x1100, 0x555}}, {9, {0, 0xfff, 0x1000, 0x2800}}, {11, {0, 0xfff, 0x1100, 0x2aa}}};
        for (const auto &w : was) {
            assert(!ask(c, m, A::SetUp, w.number).why);
            static const uint32_t place[] = {0, 8, 0x10, 0x14};
            for (unsigned i = 0; i < 4; ++i) assert(m.r[0x41000 + 64 * w.number + place[i]] == w.v[i]);
        }
        for (uint32_t o : {0x80u, 0x88u, 0x08u}) assert(m.r[0x42000 + o] == 1u << 9);
        for (uint32_t o = 0x10; o <= 0x38; o += 8) assert(!m.r[0x42000 + o]);
        assert(m.r[0x42040] == (1u << 12 | 1u << 6 | 1u << 22 | 1u << 9 | 1u << 11));
        assert(!ask(c, m, A::On, 9).why && !ask(c, m, A::Off, 9).why && ask(c, m, A::Look, 9).state == 2);
        m.r[0x41000 + 64 * 6 + 0x14] = 77; m.wrote.clear();                                                        // set up by somebody else: as it is
        assert(ask(c, m, A::SetUp, 6).size == 77 && m.wrote.empty());
    }
    {   // The sound's driver asks for its three, and gets what it used to write by itself. A share that is there already stays; without a platform driver nothing is set up.
        struct Client { Model m; Cache &c = zeroed(); bool there = true; bool ask(CacheAsk &a) { if (there) c.ask(m, a); return there; } bool lookCache(unsigned n, CacheAsk &a) { a.what = A::Look; a.number = n; return ask(a); }
            bool changeCache(CacheAsk::What w, unsigned n, CacheAsk &a) { a.what = w; a.number = n; return ask(a); } } k;
        k.m.r[0x42080] = ~0u; k.m.r[0x41000 + 64 * 22 + 0x14] = 77;
        surface8::CacheShare share;
        assert(share.run(k) && !share.before[0] && share.after[0] == 0x1d55 && share.after[1] == 0x555 && share.before[2] == 77 && share.after[2] == 77);
        assert(k.m.r[0x41300] == 0x7ff && !k.m.r[0x41308] && k.m.r[0x41310] == 0x7100 && k.m.r[0x42080] == ~(1u << 12 | 1u << 6) && k.m.r[0x42040] == (1u << 12 | 1u << 6));
        for (const auto &w : k.m.wrote) assert((w.first & 4095) || w.first >= 33 * 4096);                          // none is turned on: the sound processor does that
        k.there = false; assert(!share.run(k));
        k.there = true; k.m.r.clear(); k.m.r[0x64000] = 0x05000000; k.c.banks = 0; k.m.wrote.clear(); assert(!share.run(k) && k.m.wrote.empty());
    }
    {   // Before each register somebody is told, with exactly what follows; and where he says no, nothing more is written, and the next time it begins anew.
        struct Told { Model *m; std::vector<std::pair<uint32_t, uint32_t>> list; size_t most; } t;
        const auto next = [](void *who, uint32_t at, uint32_t value) { auto &t = *static_cast<Told *>(who); assert(t.list.size() == t.m->wrote.size()); if (t.list.size() == t.most) return false; t.list.push_back({at, value}); return true; };
        for (size_t stop = 0; stop <= 14; ++stop) {
            Model m; auto &c = zeroed(); t = {&m, {}, stop};
            CacheAsk a{}; a.what = A::SetUp; a.number = 9; a.next = next; a.who = &t;
            c.ask(m, a);
            assert(t.list == m.wrote && m.wrote.size() == stop && a.why == (stop == 14 ? A::Fine : A::NotSaid) && !a.size == (stop < 14));
            if (stop < 14) { assert(ask(c, m, A::On, 9).why == A::NotSetUp); assert(!ask(c, m, A::SetUp, 9).why && ask(c, m, A::Look, 9).size == 0x2800); continue; }
            t.list = m.wrote; t.most = stop; a.what = A::On; c.ask(m, a); assert(a.why == A::NotSaid && a.state == 2 && m.wrote.size() == stop);
        }
    }
    {   // What is refused, without a word to the hardware.
        Model m; auto &c = zeroed();
        for (unsigned n : {0u, 2u, 18u, 32u, 99u}) assert(ask(c, m, A::SetUp, n).why == A::NoShare);
        m.opens = false; assert(ask(c, m, A::SetUp, 1).why == A::NoWindow); m.opens = true;
        m.r[0x64000] = 0x05000000; assert(ask(c, m, A::SetUp, 1).why == A::OtherCache); m.r[0x64000] = 0x06000000; m.r[0x6400c] = 0xd0000000; assert(ask(c, m, A::SetUp, 1).why == A::OtherCache);
        assert(m.wrote.empty()); m.r[0x6400c] = 0xc0000000; assert(!ask(c, m, A::SetUp, 1).why);
        m.sticks = true; assert(ask(c, m, A::On, 1).why == A::NotDone);                                            // never through: it says so and does not hang
    }
    for (int round = 0; round < 300; ++round) {     // Everybody at once: no share loses its bit.
        Model m; auto &c = zeroed(); m.threads = true; m.r[0x42010] = ~0u;
        std::vector<std::thread> all;
        for (const auto &s : Cache::shares) all.emplace_back([&, n = s.number] { assert(!ask(c, m, A::SetUp, n).why && !ask(c, m, A::On, n).why); });
        for (auto &t : all) t.join();
        assert(m.r[0x42040] == (1u << 1 | 1u << 12 | 1u << 6 | 1u << 22 | 1u << 9 | 1u << 11) && m.r[0x42010] == ~m.r[0x42040] && m.r[0x42080] == 1u << 9);
    }
    puts("the system cache in one place: ok");
}
