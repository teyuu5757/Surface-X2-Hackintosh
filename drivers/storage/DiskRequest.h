// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.5. What the system asks of the internal disk, before the disk hears of it: which requests are served at all, and in which order.
// 27.3-0.1.6: also requests to write, but only to sectors of our own partitions.
#pragma once
#include <stdint.h>

namespace surface6 {
// The parts of the disk that are ours, from its own table (NvmeDisk.h, OWNED). Nothing else on it is ever written.
struct DiskOwn {
    static constexpr unsigned most = 3;
    struct { uint64_t first, count; } part[most];
    unsigned count;
    // Within one of them, from the first sector to the last. Two that touch are still two.
    constexpr bool holds(uint64_t first, uint64_t n) const
    {
        for (unsigned i = 0; i < count && i < most; ++i)
            if (n && first >= part[i].first && first - part[i].first < part[i].count && n <= part[i].count - (first - part[i].first)) return true;
        return false;
    }
};
struct DiskRequest {
    enum Kind : unsigned { Read, Write, Flush, Free };         // FREE: COUNT places of a list, each judged like a write
    enum Verdict : unsigned { Fine, Foreign, Outside };
    DiskRequest *next;
    uint64_t first, count;      // sectors
    unsigned kind;
    bool through;               // to the medium itself
    // While it is served (DiskLanes.h): the sectors given out, the first one that failed, those that are done; its pieces under way, and what
    // went wrong, 0 nothing.
    uint64_t sent, bad, good;
    unsigned open, why;
    static constexpr Verdict judge(unsigned kind, uint64_t first, uint64_t count, uint64_t sectors, const DiskOwn &own)
    {
        if (kind == Flush) return Fine;
        if (!count || first >= sectors || count > sectors - first) return Outside;
        return kind == Read || ((kind == Write || kind == Free) && own.holds(first, count)) ? Fine : Foreign;
    }
};
// How much of the disk's time FREE may take. Nothing else is under way while the disk does it, some disks take long (known of Samsung's with APFS, which
// names all that is free when a volume is mounted), and it is only advice: what is left out the system says again at the next start. So a command that took
// more than SHORT is followed by a pause of twenty times as long, in which free places are not passed on.
struct FreePace {
    static constexpr uint64_t shortUs = 2000, times = 20;
    uint64_t until;
    bool may(uint64_t now) const { return now >= __atomic_load_n(&until, __ATOMIC_RELAXED); }
    void took(uint64_t from, uint64_t now) { if (now - from > shortUs) __atomic_store_n(&until, now + times * (now - from), __ATOMIC_RELAXED); }
};
// First come, first served. The caller has the lock.
template<class T> struct DiskLine {
    T *head = nullptr, *tail = nullptr;
    void add(T *r)
    {
        r->next = nullptr;
        if (tail) tail->next = r; else head = r;
        tail = r;
    }
    T *take()
    {
        T *r = head;
        if (r && !(head = static_cast<T *>(r->next))) tail = nullptr;
        return r;
    }
};
// What was asked and what came of it, for the journal. Several threads count.
struct DiskCount {
    unsigned reads, kib, writes, wrote, flushes, errors, refused, slowest, deepest, handed, frees, freed, kept;      // KIB read and WROTE; FREED: MiB; KEPT: free places that were not passed on; slowest in microseconds; DEEPEST: commands at once; HANDED: jobs for helpers
    static void add(unsigned &to, unsigned n = 1) { __atomic_add_fetch(&to, n, __ATOMIC_RELAXED); }
    bool same(const DiskCount &o) const
    {
        return reads == o.reads && kib == o.kib && writes == o.writes && wrote == o.wrote && flushes == o.flushes && errors == o.errors &&
               refused == o.refused && slowest == o.slowest && deepest == o.deepest && frees == o.frees;
    }
};
} // namespace surface6
