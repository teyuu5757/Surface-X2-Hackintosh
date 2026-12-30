// SPDX-License-Identifier: MIT
// 27.3-0.2.8. The driver's own lines that give work to the helpers and let them sleep (hand() and help() of SurfaceNVMe.cpp, put into
// helpers.inc by test_storage.py), with real threads. A job that nobody is woken for would hold up the system's disk: every job must be
// done soon after it was handed out, whatever the helpers were doing at that moment, and a helper that looks already is not joined by another.
#undef NDEBUG
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>
#include "../../drivers/storage/DiskLanes.h"

struct IOLock { std::mutex m; std::condition_variable c; };
static std::atomic<unsigned> wakes{0}, slept{0};
static void IOLockLock(IOLock *l) { l->m.lock(); }
static void IOLockUnlock(IOLock *l) { l->m.unlock(); }
static void IOLockWakeup(IOLock *l, void *, bool one) { ++wakes; if (one) l->c.notify_one(); else l->c.notify_all(); }
constexpr int THREAD_UNINT = 0;
static void IOLockSleep(IOLock *l, void *, int) { ++slept; std::unique_lock<std::mutex> u(l->m, std::adopt_lock); l->c.wait(u); u.release(); }
namespace surface6 {
static uint64_t uptimeUs() { return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }
}
struct End {};
struct Work { std::atomic<unsigned> done{0}; };
struct Lanes {
    struct Job { Work *of; unsigned us; };
    std::atomic<unsigned> ran{0};
    void run(const Job &j)
    {
        if (!j.of) throw End{};
        for (const uint64_t from = surface6::uptimeUs(); j.us && surface6::uptimeUs() - from < j.us;) {}
        ++ran;
        j.of->done.store(1, std::memory_order_release);
    }
};
struct SurfaceNVMe {
    struct { void spin() { std::this_thread::yield(); } } board;
    Lanes lanes;
    surface6::DiskCrew<Lanes::Job, 128> crew{};
    IOLock lock, *bench = &lock;
    unsigned helpers = 3, sleepers = 0, lookers = 0;
    bool hand(const Lanes::Job &j);
    void help();
};
#include "helpers.inc"

static void pause(unsigned us) { for (const uint64_t from = surface6::uptimeUs(); surface6::uptimeUs() - from < us;) {} }
static void look(unsigned helpers)
{
    auto &d = *new SurfaceNVMe;     // stays: a helper of the driver never ends, and here one may still leave its lock
    d.helpers = helpers;
    wakes = slept = 0;
    d.crew.begin();
    std::vector<std::thread> t;
    for (unsigned i = 0; i < d.helpers; ++i) t.emplace_back([&d] { try { d.help(); } catch (End) {} });
    unsigned jobs = 0;
    uint64_t slowest = 0;
    // One to eight jobs at a time, long and short, with pauses round the 100 us after which a helper goes to sleep.
    static Work w[8];
    unsigned seed = 12345;
    const auto some = [&](unsigned n) { seed = seed * 1103515245 + 12345; return (seed >> 16) % n; };
    for (unsigned round = 0; round < 12000; ++round) {
        const unsigned n = 1 + some(8);
        const uint64_t from = surface6::uptimeUs();
        for (unsigned i = 0; i < n; ++i) { w[i].done = 0; assert(d.hand({&w[i], some(4) ? 0 : some(30)})); ++jobs; }
        for (unsigned i = 0; i < n; ++i)
            while (!w[i].done.load(std::memory_order_acquire)) { assert(surface6::uptimeUs() - from < 5000000); std::this_thread::yield(); }
        if (const uint64_t took = surface6::uptimeUs() - from; took > slowest) slowest = took;
        pause(some(3) ? some(20) : 85 + some(40));
    }
    assert(d.lanes.ran == jobs && d.crew.empty() && slept > 100 && wakes > 100);
    // Single jobs one soon after the other: whoever did the last one still looks, so nobody is woken.
    const auto calm = [&](unsigned times) {
        const unsigned before = wakes;
        for (unsigned i = 0; i < times; ++i) {
            w[0].done = 0;
            assert(d.hand({&w[0], 0}));
            while (!w[0].done.load(std::memory_order_acquire)) std::this_thread::yield();
            pause(10);
        }
        return wakes - before;
    };
    // Another program may hold up this one for a moment, so the best of five counts. 27.3-0.2.7 had more than 100.
    unsigned needless = ~0u;
    for (unsigned i = 0; i < 5; ++i) if (const unsigned n = calm(3000); n < needless) needless = n;
    assert(needless < 30);
    for (unsigned i = 0; i < d.helpers; ++i) { while (!d.hand({nullptr, 0})) {} }
    // An end counts its helper as busy, so the others are woken for theirs; whoever still sleeps is woken here.
    for (auto &x : t) x.join();
    printf("PASS %u jobs by %u helper(s), none forgotten, the slowest round %llu us; %u wake-ups for 3000 single jobs in a row\n", jobs, helpers,
           (unsigned long long)slowest, needless);
}
// With one alone nobody else picks up what it has missed.
int main() { look(1); look(3); }
