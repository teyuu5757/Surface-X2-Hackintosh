// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// platform/Watch.h: the time runs out only if nobody renews it, there is one thread at the most, and none is missing when it is wanted.
#include "../../platform/Watch.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <random>
#include <thread>
#include <vector>
using surface6::Watch;

int main()
{
    bool start;
    {
        Watch w{};
        for (int bad : {-1, 1, 59, 601, 2000000000}) assert(!w.want(bad, start) && !start && !w.left);
        assert(Watch::within(1) == 60 && Watch::within(480) == 480 && Watch::within(9999) == 600);
        // Nobody says a word.
        assert(w.want(60, start) && start);
        for (unsigned s = 0; s < 59; ++s) assert(w.second() == Watch::Wait && w.left == 59 - s);
        assert(w.second() == Watch::Over && !w.left);
    }
    {
        // Renewed again and again, with the one thread; and then no longer.
        Watch w{};
        assert(w.want(60, start) && start);
        for (unsigned s = 0; s < 1000; ++s) { assert(w.second() == Watch::Wait); if (s % 50 == 49) assert(w.want(60, start) && !start); }
        assert(w.want(0, start) && !start && w.second() == Watch::End && !w.runs);
        assert(w.want(0, start) && !start && !w.runs && w.want(600, start) && start && w.left == 600);
        // Off and on before the thread has looked: it goes on, and no second one is started.
        assert(w.want(0, start) && w.want(300, start) && !start && w.second() == Watch::Wait && w.left == 299);
    }
    // Somebody switches while a thread counts without a pause: it ends when it is not needed, a new one comes when it is, and never do two count.
    // The one before may still be on its way out of its last second() when the new one begins, for it has given the work back in the middle of that. But it must not go on: until all others
    // are gone the new one holds the work and waits, and nobody may be told to wait for another second meanwhile.
    Watch w{};
    std::atomic<unsigned> alive{0}, seconds{0};
    std::vector<std::thread> threads;
    std::minstd_rand dice(5);
    for (unsigned i = 0; i < 3000; ++i) {
        assert(w.want(dice() % 2 ? 60 + int(dice() % 500) : 0, start));
        if (!start) continue;
        threads.emplace_back([&] {
            ++alive;
            const unsigned had = seconds;
            while (alive != 1) std::this_thread::yield();
            assert(seconds == had);
            Watch::What what;
            while ((what = w.second()) == Watch::Wait) ++seconds;
            // As the machine would restart now, this one counts no more: the next wish starts another.
            --alive;
            if (what == Watch::Over) __atomic_store_n(&w.runs, 0u, __ATOMIC_SEQ_CST);
        });
    }
    (void)w.want(0, start);
    for (auto &t : threads) t.join();
    assert(!w.left);
    puts("PASS Watch.h: renewed as often as one likes, over only when nobody does, and one thread at the most");
}
