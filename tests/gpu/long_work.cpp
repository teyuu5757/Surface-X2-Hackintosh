// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Which command buffers the GPU driver tells of (drivers/gpu/turnip/patches/0033): LongWork.h is taken out of the patch by test_gpu.py.
#undef NDEBUG
#include "LongWork.h"
#include <cassert>
#include <cstdio>
#include <thread>
#include <vector>
int main()
{
    std::atomic<uint32_t> told{0}; constexpr uint64_t ms = 1000000;
    for (int i = 0; i < 1000; ++i) assert(!LongWork::tell(20 * ms - 1, told)); assert(!told);        // an ordinary one costs no place
    for (int i = 0; i < 8; ++i) assert(LongWork::tell(20 * ms, told)); for (int i = 0; i < 1000; ++i) assert(!LongWork::tell(3600000 * ms, told));
    for (int round = 0; round < 50; ++round) {     // many queues at once: eight, not one more
        std::atomic<uint32_t> own{0}, yes{0}; std::vector<std::thread> t;
        for (int k = 0; k < 8; ++k) t.emplace_back([&] { for (int i = 0; i < 100; ++i) yes += LongWork::tell(50 * ms, own); }); for (auto &x : t) x.join(); assert(yes == 8); }
    LongWork w; w.render(2880, 1920); w.render(5120, 16); w.render(1, 1); assert(w.renders == 3 && w.width == 2880 && w.height == 1920);
    w.render(65536, 65536); assert(w.width == 65536 && w.height == 65536 && !w.computes && !w.blits); w.render(2880, 1920); assert(w.width == 65536);
    puts("PASS long work of the GPU: from 20 ms on, eight of a program");
}
