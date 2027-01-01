// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// platform/SecureCall.h with a secure world that deals with one call at a time: whoever comes meanwhile is told to wait and gets a number; when it is
// called by that number and the way is free, the call is done. Several drivers at once each get their own answer, and nobody is told to wait.
#undef NDEBUG
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <map>
#include <mutex>
#include <thread>
#include <vector>
#include "../../platform/SecureCall.h"
using surface6::SecureCall;

struct World {
    std::mutex m;
    bool inside = false;
    uint64_t next = 100, waited = 0, done = 0;
    std::map<uint64_t, uint64_t> kept;                          // number -> what was asked
    std::map<uint64_t, std::pair<uint64_t, unsigned>> open;     // session -> what was asked, how many interruptions are left
    unsigned busy = 0;                                          // answers "busy" that often
    static uint64_t result(uint64_t asked) { return asked * 7 + 3; }
    // One entry; ASKED decides the answer, so that a mixed-up one is seen.
    SecureCall::Answer enter(uint64_t fn, uint32_t, uint64_t a, uint64_t b, uint64_t, uint64_t, uint64_t session)
    {
        uint64_t asked = a << 32 | b;
        {
            std::lock_guard<std::mutex> g(m);
            unsigned left = unsigned(asked % 4);
            if (fn == 1) { assert(open.count(session)); asked = open[session].first; left = open[session].second; open.erase(session); }
            else if (fn == SecureCall::resume) {
                assert(kept.count(a));
                if (inside) return {2, 0, a, 0, 0};
                asked = kept[a]; kept.erase(a); left = 0;
            } else if (inside) { ++waited; kept[++next] = asked; return {2, 0, next, 0, 0}; }
            if (busy) { --busy; return {-12, 0, 0, 0, 0}; }
            if (left) { open[++next] = {asked, left - 1}; return {1, 0, 0, 0, next}; }
            inside = true;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(200));
        std::lock_guard<std::mutex> g(m);
        inside = false;
        ++done;
        return {0, 0, result(asked), asked, 0};
    }
};
static World world;
static SecureCall::Answer raw(uint64_t f, uint32_t k, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t s) { return world.enter(f, k, a, b, c, d, s); }
static void sleep_(unsigned ms) { std::this_thread::sleep_for(std::chrono::microseconds(50 * ms)); }

int main()
{
    unsigned turn = 0;
    std::vector<std::thread> drivers;
    for (unsigned who = 1; who <= 4; ++who) drivers.emplace_back([&, who] {
        for (unsigned i = 0; i < 300; ++i) {
            const auto r = SecureCall::make(turn, raw, sleep_, 0x42000201, 0x82, who, i, 0, 0);
            assert(r.fine() && r.x2 == World::result(uint64_t(who) << 32 | i));
        }
    });
    for (auto &t : drivers) t.join();
    assert(!turn && world.done == 1200 && !world.waited && world.kept.empty() && world.open.empty());
    // Somebody who does not stand in the line, as the firmware itself: then ours is told to wait, comes again by its number, and gets its own answer.
    std::atomic<bool> end{false};
    std::thread other([&] { while (!end) { (void)raw(0x42000101, 0, 9, 4, 0, 0, 0); std::this_thread::sleep_for(std::chrono::microseconds(100)); } });
    for (unsigned i = 0; i < 300 || world.waited < 20; ++i) {
        const auto r = SecureCall::make(turn, raw, sleep_, 0x42000201, 0x82, 5, 4 * i, 0, 0);
        assert(i < 200000 && r.fine() && r.x2 == World::result(5ull << 32 | 4 * i));
    }
    end = true;
    other.join();
    // Busy a few times, and for too long: then the caller hears of it, and the turn is free again.
    world.busy = 3;
    assert(SecureCall::make(turn, raw, sleep_, 0x42000201, 0, 6, 8, 0, 0).fine());
    world.busy = 1000;
    assert(SecureCall::make(turn, raw, sleep_, 0x42000201, 0, 6, 8, 0, 0).x0 == -12 && !turn);
    printf("PASS four drivers one after another, %llu calls; a foreign one before ours %llu times\n", (unsigned long long)world.done, (unsigned long long)world.waited);
}
