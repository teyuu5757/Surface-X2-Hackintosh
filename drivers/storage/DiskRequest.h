// SPDX-License-Identifier: MIT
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
    enum Kind : unsigned { Read, Write, Flush };
    enum Verdict : unsigned { Fine, Foreign, Outside };
    DiskRequest *next;
    uint64_t first, count;      // sectors
    unsigned kind;
    static constexpr Verdict judge(unsigned kind, uint64_t first, uint64_t count, uint64_t sectors, const DiskOwn &own)
    {
        if (kind == Flush) return Fine;
        if (!count || first >= sectors || count > sectors - first) return Outside;
        return kind == Read || (kind == Write && own.holds(first, count)) ? Fine : Foreign;
    }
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
// What was asked and what came of it, for the journal.
struct DiskCount {
    unsigned reads, kib, writes, wrote, flushes, errors, refused, slowest;      // KIB read and WROTE; slowest in microseconds
    bool same(const DiskCount &o) const
    {
        return reads == o.reads && kib == o.kib && writes == o.writes && wrote == o.wrote && flushes == o.flushes && errors == o.errors &&
               refused == o.refused && slowest == o.slowest;
    }
};
} // namespace surface6
