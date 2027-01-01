// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/video/PictureCopy.h with real threads: every row of every picture is where it belongs, nothing beside it is touched, and no helper works on a
// picture that is finished.
#undef NDEBUG
#include <atomic>
#include <cassert>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <random>
#include <thread>
#include <vector>
#include "../../drivers/video/PictureCopy.h"
using namespace surface9;

struct Host {
    std::mutex m;
    std::condition_variable c;
    void lock() { m.lock(); }
    void unlock() { m.unlock(); }
    void sleep(void *) { std::unique_lock<std::mutex> u(m, std::adopt_lock); c.wait(u); u.release(); }
    void wake(void *) { c.notify_all(); }
};
struct Order { const Picture *p; std::atomic<uint64_t> cleaned; std::atomic<bool> alive; std::atomic<unsigned> done; };

int main()
{
    std::mt19937 dice(4320);
    unsigned pictures = 0, helped = 0;
    for (const unsigned helpers : {0u, 1u, 3u}) {
        Host host;
        CopyCrew<Host> crew(host);
        std::atomic<bool> end{false};
        std::vector<std::thread> people;
        crew.helpers = helpers;
        for (unsigned i = 0; i < helpers; ++i) people.emplace_back([&] { crew.help([&] { return end.load(); }); });
        static std::atomic<unsigned> others;
        static thread_local bool main = false;
        main = true;
        others = 0;
        for (unsigned round = 0; round < 1500; ++round) {
            const uint32_t w = 2 * (1 + dice() % 300), h = 1 + dice() % 90, stride = w + dice() % 70, r0 = w + dice() % 50, r1 = w + dice() % 50;
            std::vector<uint8_t> in(size_t(stride) * (h + (h + 1) / 2)), y(size_t(r0) * h + 64, 0xee), uv(size_t(r1) * ((h + 1) / 2) + 64, 0xee);
            for (auto &b : in) b = uint8_t(dice() % 200);
            const Picture p{{y.data(), uv.data()}, {in.data(), in.data() + size_t(stride) * h}, {r0, r1}, stride, {w, w}, {h, (h + 1) / 2}};
            Order o{&p, {0}, {true}, {0}};
            crew.run([](void *c, unsigned n) {
                auto &o = *static_cast<Order *>(c);
                assert(o.alive);
                if (!main) ++others;
                o.p->piece(n, [&](const uint8_t *, uint64_t bytes) { o.cleaned += bytes; });
                ++o.done;
            }, &o, Picture::pieces);
            assert(o.done == Picture::pieces);
            o.alive = false;
            for (uint32_t r = 0; r < h; ++r) for (uint32_t x = 0; x < r0; ++x) assert(y[size_t(r) * r0 + x] == (x < w ? in[size_t(r) * stride + x] : 0xee));
            for (uint32_t r = 0; r < (h + 1) / 2; ++r) for (uint32_t x = 0; x < r1; ++x) assert(uv[size_t(r) * r1 + x] == (x < w ? in[size_t(h + r) * stride + x] : 0xee));
            for (size_t i = size_t(r0) * h; i < y.size(); ++i) assert(y[i] == 0xee);
            assert(o.cleaned >= uint64_t(w) * (h + (h + 1) / 2));
            ++pictures;
        }
        { std::lock_guard<std::mutex> l(host.m); end = true; host.c.notify_all(); }
        for (auto &t : people) t.join();
        helped += others;
        assert(!helpers || others);
    }
    printf("PASS the copies: %u pictures, %u pieces of them by helpers\n", pictures, helped);
}
