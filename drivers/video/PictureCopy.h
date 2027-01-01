// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A decoded picture goes from the video unit's buffer into the program's surface. Most of the time is not the copying but the pages of the surface, which
// the kernel enters one by one as they are touched: 5.6 ms for a picture in 4K, and about 21 ms in 8K, of which there are to be 60 a second (27.3-0.3.5,
// measured, and by its size). So a large picture is cut into pieces, and three helpers do them together with the thread that brought it.
//
// Only one picture is copied at a time: the caller has the unit's lock.
#pragma once
#include <stdint.h>
#include <string.h>

namespace surface9 {
struct Picture {
    uint8_t *to[2];             // luma and chroma
    const uint8_t *from[2];
    uint64_t toRow[2], fromRow; // from one row to the next
    uint32_t bytes[2], rows[2];
    static constexpr unsigned pieces = 8;

    // CLEAN(start, bytes): out of the processor's caches, for whoever shows it.
    template<class Clean> void piece(unsigned n, Clean clean) const
    {
        for (unsigned p = 0; p < 2; ++p) {
            const uint32_t first = uint32_t(uint64_t(rows[p]) * n / pieces), end = uint32_t(uint64_t(rows[p]) * (n + 1) / pieces);
            for (uint32_t r = first; r < end; ++r) memcpy(to[p] + r * toRow[p], from[p] + r * fromRow, bytes[p]);
            if (first < end) clean(to[p] + first * toRow[p], (end - first - 1) * toRow[p] + bytes[p]);
        }
    }
};

// HOST: lock(), unlock(), sleep(event), with the lock, which it has again afterwards, wake(event), for all who sleep there.
template<class Host> struct CopyCrew {
    using Work = void (*)(void *context, unsigned piece);
    Host &host;
    unsigned helpers = 0;
    explicit CopyCrew(Host &h) : host(h) {}

    // Does all PIECES of WORK, and returns when the last one is done.
    void run(Work work, void *context, unsigned pieces)
    {
        if (!helpers || pieces < 2) { for (unsigned i = 0; i < pieces; ++i) work(context, i); return; }
        host.lock();
        job = {work, context, pieces, job.round + 1};
        __atomic_store_n(&left, pieces, __ATOMIC_RELAXED);
        __atomic_store_n(&next, uint64_t(job.round) << 32, __ATOMIC_RELEASE);
        const Job mine = job;
        host.wake(&job);
        host.unlock();
        take(mine);
        host.lock();
        while (__atomic_load_n(&left, __ATOMIC_ACQUIRE)) host.sleep(&left);
        host.unlock();
    }
    // A helper's life. ENOUGH: for a test, which wants to end.
    template<class Enough> void help(Enough enough)
    {
        for (uint32_t seen = 0;;) {
            host.lock();
            while (job.round == seen && !enough()) host.sleep(&job);
            const Job mine = job;
            host.unlock();
            if (enough()) return;
            seen = mine.round;
            take(mine);
        }
    }
private:
    struct Job { Work work; void *context; unsigned pieces; uint32_t round; } job{};
    uint64_t next = 0;          // the round, and the piece that nobody has yet
    unsigned left = 0;

    // Who comes late finds the next round's number and takes nothing: what he knows of the job is of the past, and its context is gone.
    void take(const Job &j)
    {
        for (;;) {
            uint64_t n = __atomic_load_n(&next, __ATOMIC_ACQUIRE);
            if (uint32_t(n >> 32) != j.round || uint32_t(n) >= j.pieces) return;
            if (!__atomic_compare_exchange_n(&next, &n, n + 1, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) continue;
            j.work(j.context, unsigned(uint32_t(n)));
            if (!__atomic_sub_fetch(&left, 1, __ATOMIC_ACQ_REL)) { host.lock(); host.wake(&left); host.unlock(); }
        }
    }
};
} // namespace surface9
