// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/cpu/IdleClock.h: cores of a group that go idle and come back in the same moment, in EVERY order in which their steps can follow each other. Each core is a thread of its own here (ucontext) that
// stops wherever another one may come in between; who goes on is chosen from a list, and all lists are gone through. What has to hold at every end: a group with work has the level that the driver wants.
#undef NDEBUG
#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE
#include <ucontext.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <functional>
#include <new>
#include <thread>
#include <vector>
#include "../../drivers/cpu/IdleClock.h"

enum For : unsigned { Nothing, Lock, Empty };      // what one waits for: then he goes on only when it is there, for to let him look again and again is no other order
static void stop(For waits = Nothing);
struct Io {
    unsigned level[2] = {}, rung[2] = {}, words = 0;
    bool fine = false, early = false;           // also between the two words; also before a core has said that it is inside
    void write(unsigned n, unsigned name) { level[n] = name; ++words; if (fine) stop(); rung[n] = level[n]; ++words; if (fine) stop(); }      // the power processor looks at the level when the bell rings
    void relax() { stop(Lock); }
    void between(unsigned where) { if (where || early) stop(); }
};
using Idle = surface6::IdleClock<Io>;
struct World {
    static constexpr unsigned most = 4;
    ucontext_t home{}, at[most]{};
    std::function<void()> does[most];
    bool over[most]{};
    For waits[most]{};
    unsigned many = 0, running = 0;
    Idle idle{};
} *world;
static char stacks[World::most][64 * 1024];
static void stop(For waits)
{
    if (!world || world->running == World::most) return;
    world->waits[world->running] = waits;
    swapcontext(&world->at[world->running], &world->home);
}
static void enter() { World &w = *world; w.does[w.running](); w.over[w.running] = true; w.waits[w.running] = Nothing; }
static unsigned long long orders;

// All orders of what MAKE sets up; GOOD looks at each end.
static void all(const std::function<void(World &)> &make, const std::function<void(World &)> &good)
{
    std::vector<std::pair<unsigned, unsigned>> path;            // which of how many
    static World w;
    for (;;) {
        w.~World();
        new (&w) World();
        world = &w;
        w.running = World::most;
        make(w);
        for (unsigned i = 0; i < w.many; ++i) {
            getcontext(&w.at[i]);
            w.at[i].uc_stack.ss_sp = stacks[i];
            w.at[i].uc_stack.ss_size = sizeof(stacks[i]);
            w.at[i].uc_link = &w.home;
            makecontext(&w.at[i], enter, 0);
        }
        for (size_t step = 0;; ++step) {
            unsigned can[World::most], n = 0, left = 0;
            bool free = true;
            for (const auto &g : w.idle.group) free &= !g.held;
            for (unsigned i = 0; i < w.many; ++i) { left += !w.over[i]; if (!w.over[i] && (w.waits[i] == Lock ? free : w.waits[i] == Empty ? w.idle.empty() : true)) can[n++] = i; }
            if (!left) break;
            assert(n);                                          // or they would wait for each other
            if (step == path.size()) path.push_back({0, n});
            assert(path[step].second == n);
            w.running = can[path[step].first];
            w.waits[w.running] = Nothing;
            swapcontext(&w.home, &w.at[w.running]);
            w.running = World::most;
        }
        ++orders;
        good(w);
        while (!path.empty() && path.back().first + 1 == path.back().second) path.pop_back();
        if (path.empty()) break;
        ++path.back().first;
    }
    world = nullptr;
}
static unsigned behind;                  // who worked when the end was through
static constexpr unsigned first = 6, high = 13, low = 0;
static void setUp(World &w, unsigned working)
{
    auto &i = w.idle;
    i.begin(19200, 1);
    i.set(1, high);
    i.allow(1, true, low);
    for (unsigned c = first + 5; c >= first; --c) if (!(working >> (c - first) & 1)) i.changed(c, true, 100);
    i.group[1].last = 1u << 30;             // the last rest was long
    i.io.words = 0;
}
static void right(World &w)
{
    const auto &g = w.idle.group[1];
    assert(!g.held && g.written == w.idle.io.level[1] && w.idle.io.level[1] == w.idle.io.rung[1]);
    if (g.working) assert(g.written == g.target);
    else assert(g.written == g.target || g.written == low);
    assert(w.idle.empty());
}

int main()
{
#ifndef THREADS             // with a sanitizer only what follows with real threads
    // One comes as the last one goes; the one that goes comes back; both do both; a third beside them.
    all([](World &w) { setUp(w, 1); w.idle.io.fine = true; w.many = 2; w.does[0] = [&w] { w.idle.changed(6, true, 1000000); }; w.does[1] = [&w] { w.idle.changed(7, false, 1000001); }; },
        [](World &w) { right(w); assert(w.idle.group[1].working == 2 && w.idle.io.level[1] == high); });
    const unsigned long long one = orders;
    all([](World &w) { setUp(w, 1); w.many = 2; w.does[0] = [&w] { w.idle.changed(6, true, 1000000); w.idle.changed(6, false, 1000002); }; w.does[1] = [&w] { w.idle.changed(7, false, 1000001); w.idle.changed(7, true, 1000003); }; },
        [](World &w) { right(w); assert(w.idle.group[1].working == 1 && w.idle.io.level[1] == high); });
    all([](World &w) { setUp(w, 3); w.many = 2; w.does[0] = [&w] { w.idle.changed(6, true, 1000000); }; w.does[1] = [&w] { w.idle.changed(7, true, 1000001); }; },
        [](World &w) { right(w); assert(!w.idle.group[1].working && w.idle.io.level[1] == low && w.idle.group[1].falls == 1); });
    all([](World &w) { setUp(w, 1); w.many = 3; w.does[0] = [&w] { w.idle.changed(6, true, 1000000); }; w.does[1] = [&w] { w.idle.changed(7, false, 1000001); }; w.does[2] = [&w] { w.idle.changed(8, false, 1000002); }; },
        [](World &w) { right(w); assert(w.idle.group[1].working == 6 && w.idle.io.level[1] == high); });
    // The driver sets another level, or takes the right to fall away, in the middle of it.
    for (const unsigned to : {17u, 5u, low})
        all([to](World &w) { setUp(w, 1); w.many = 3; w.does[0] = [&w] { w.idle.changed(6, true, 1000000); }; w.does[1] = [&w] { w.idle.changed(7, false, 1000001); }; w.does[2] = [&w, to] { w.idle.set(1, to); }; },
            [to](World &w) { right(w); assert(w.idle.io.level[1] == to); });
    all([](World &w) { setUp(w, 1); w.many = 2; w.does[0] = [&w] { w.idle.changed(6, true, 1000000); }; w.does[1] = [&w] { w.idle.allow(1, false, low); }; },
        [](World &w) { right(w); assert(w.idle.io.level[1] == high); });
    // The end, while one is on its way in: behind EMPTY nothing is written any more.
    all([](World &w) {
            setUp(w, 1); w.many = 2; w.idle.io.early = true;
            w.does[0] = [&w] { w.idle.changed(6, true, 1000000); };
            w.does[1] = [&w] { w.idle.end(); stop(); while (!w.idle.empty()) stop(Empty); behind = w.idle.group[1].working; w.idle.allow(1, false, low); };
        }, [](World &w) { right(w); assert(w.idle.io.level[1] == high && w.idle.group[1].working == behind); });
    // The end and a new beginning at once, while one is still on its way in from before and then says something new: the old word counts for nothing, the new one does, whatever lies in between.
    for (const bool none : {false, true})
        all([none](World &w) {
                setUp(w, 1); w.many = 2; w.idle.io.early = true;
                w.does[0] = [&w, none] { w.idle.changed(6, true, 1000000); w.idle.changed(6, none, 3000000); };
                w.does[1] = [&w] { stop(); w.idle.end(); stop(); while (!w.idle.empty()) stop(Empty); stop(); w.idle.allow(1, false, low); assert(w.idle.io.level[1] == high); stop(); w.idle.begin(19200, 2000000); stop(); w.idle.allow(1, true, low); };
            }, [none](World &w) { right(w); assert(w.idle.io.level[1] == high && w.idle.group[1].working >> 1 == 0x1f && (!none || w.idle.open)); });
    // The driver's look, whose time is from before the last core went idle.
    all([](World &w) { setUp(w, 1); w.many = 2; w.does[0] = [&w] { w.idle.changed(6, true, 1000000); }; w.does[1] = [&w] { stop(); assert(w.idle.look(1, 90, 8 * 19200, 999000)); }; },
        [](World &w) { right(w); assert(w.idle.why == Idle::Fine && w.idle.io.level[1] == low); });
    printf("idle clock: %llu orders of two cores, %llu in all\n", one, orders);

    {   // The rules, without a race.
        static Idle i;
        i.begin(19200, 50);
        i.limit(2000);
        i.set(1, high); i.set(0, 9);
        for (unsigned c = 0; c < 12; ++c) i.changed(c, true, 100 + c);
        assert(!i.group[1].falls && i.io.level[1] == high);                     // not allowed to
        i.allow(1, true, low);
        const uint64_t ms = 19200;
        i.changed(7, false, 1 * ms); i.changed(7, true, 2 * ms);                // the rest before was 1 ms: too short
        assert(!i.group[1].falls);
        i.changed(7, false, 5 * ms); i.changed(7, true, 6 * ms);                // 3 ms
        assert(i.group[1].falls == 1 && i.io.level[1] == low && i.io.level[0] == 9);
        i.set(1, 17); assert(i.io.level[1] == low);                             // it has no work: that waits
        unsigned words = i.io.words;
        i.changed(8, false, 9 * ms); assert(i.io.level[1] == 17 && i.io.words == words + 2);
        i.changed(9, false, 9 * ms); i.changed(9, false, 9 * ms); i.changed(9, true, 9 * ms); assert(i.io.words == words + 2);      // others work
        i.changed(8, true, 9 * ms + 10); assert(i.group[1].falls == 2);
        // The second way out: it works at the lowest clock, whoever has done that.
        i.changed(8, false, 20 * ms);
        i.group[1].written = low; i.io.level[1] = low;
        assert(i.look(1, 50, 8 * ms, 21 * ms) && i.io.level[1] == 17 && i.group[1].repaired == 1);
        // Work of which nobody has told. One look may be wrong, for the driver may have been held up in the one before: the clock is there again, and falls again. Three in a row: over, for good.
        i.changed(8, true, 30 * ms); assert(i.io.level[1] == low);
        assert(i.look(1, 10, 8 * ms, 45 * ms) && i.io.level[1] == low);
        assert(i.look(1, 60, 8 * ms, 53 * ms) && i.io.level[1] == 17 && i.why == Idle::Fine);
        assert(i.look(1, 10, 8 * ms, 61 * ms) && i.io.level[1] == low);
        assert(i.look(1, 60, 8 * ms, 62 * ms) && i.look(1, 60, 8 * ms, 63 * ms) && i.io.level[1] == 17 && i.why == Idle::Fine);
        assert(!i.look(1, 60, 8 * ms, 64 * ms) && i.io.level[1] == 17 && i.why == Idle::Unheard);
        i.allow(1, true, low); i.changed(8, false, 70 * ms); i.changed(8, true, 80 * ms); assert(i.io.level[1] == 17);
        // A call from before the beginning, and one behind the end.
        i.end(); words = i.io.words; i.changed(8, false, 90 * ms); i.begin(19200, 100 * ms); i.changed(8, true, 99 * ms); assert(i.group[1].working == 0x3f && i.io.words == words);
        i.changed(8, true, 101 * ms); assert(i.group[1].working == 0x3b);       // what it had said before the end does not count for it
        i.changed(12, true, 200 * ms); i.changed(~0u, true, 200 * ms);
    }
    {   // A rest that was short before and is long now: the driver's look lets it fall.
        static Idle i;
        i.begin(19200, 1); i.set(1, high); i.allow(1, true, low);
        for (unsigned c = 6; c < 12; ++c) i.changed(c, true, 100);
        assert(i.look(1, 0, 8 * 19200, 200) && i.io.level[1] == high && i.look(1, 0, 8 * 19200, 3 * 19200) && i.io.level[1] == low);
    }
#endif
    {   // And with real threads, for the order of the memory: six cores of a group at once, a driver beside them.
        struct Quiet { std::atomic<unsigned> level[2]{}; void write(unsigned n, unsigned v) { level[n].store(v, std::memory_order_relaxed); } void relax() { std::this_thread::yield(); } void between(unsigned) {} };
        static surface6::IdleClock<Quiet> i;
        i.begin(1, 1); i.rest = 0; i.set(1, high); i.allow(1, true, low);
        std::vector<std::thread> t;
        // On a Mac that is busy the six take turns and are never without work together: then nothing falls, and that says nothing about the driver (the full run of 27.3-1.1.17). So every 6000th time they
        // meet: all six have said that they have no work, the clock has to come down, whoever holds the lock, and only then the first one works again.
        static std::atomic<unsigned> said{0}, seen{0};
        const auto meet = [](std::atomic<unsigned> &who, unsigned all) { ++who; while (who.load() < all) std::this_thread::yield(); };
        for (unsigned c = 6; c < 12; ++c) t.emplace_back([c, meet] { for (unsigned k = 0; k < 60000; ++k) {
            i.changed(c, true, 2 + 2 * k);
            if (k % 6000 == 0) { const unsigned all = 6 * (k / 6000 + 1); meet(said, all); while (i.io.level[1].load() != low) std::this_thread::yield(); meet(seen, all); }
            i.changed(c, false, 3 + 2 * k);
            if (i.io.level[1].load() == low && __atomic_load_n(&i.group[1].held, __ATOMIC_SEQ_CST) == 0) std::this_thread::yield();
        } });
        t.emplace_back([] { for (unsigned k = 0; k < 20000; ++k) { i.set(1, 5 + k % 12); i.look(1, 0, 1, 1); } i.set(1, high); });
        for (auto &x : t) x.join();
        assert(i.group[1].working == 0x3f && i.io.level[1] == high && i.group[1].written == high && i.empty() && i.group[1].falls >= 10);
    }
    {   // The same with an end and a new beginning again and again: whoever comes late, a group with work has its level.
        struct Quiet { std::atomic<unsigned> level[2]{}; void write(unsigned n, unsigned v) { level[n].store(v, std::memory_order_relaxed); } void relax() { std::this_thread::yield(); } void between(unsigned) {} };
        static surface6::IdleClock<Quiet> i;
        static std::atomic<uint64_t> clock{2};
        static std::atomic<bool> over{false};
        i.begin(1, 1); i.rest = 0; i.set(1, high); i.allow(1, true, low);
        std::vector<std::thread> t;
        for (unsigned c = 6; c < 12; ++c) t.emplace_back([c] { while (!over) { i.changed(c, true, clock++); i.changed(c, false, clock++); } });
        for (unsigned k = 0; k < 4000; ++k) { i.end(); while (!i.empty()) std::this_thread::yield(); i.allow(1, false, low); assert(i.io.level[1] == high); i.begin(1, clock++); i.allow(1, true, low); i.look(1, 0, 1, 1); }
        over = true;
        for (auto &x : t) x.join();
        for (unsigned c = 6; c < 12; ++c) i.changed(c, false, clock++);
        assert(i.io.level[1] == high && i.group[1].working == 0x3f && i.empty());
    }
    puts("idle clock: ok");
}
