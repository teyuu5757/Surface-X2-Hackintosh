// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Surface k27. Shared by the en0 user client and the radio worker. Never put
// scan payloads, interface identifiers or authentication material in counters.
#pragma once
#include <stdint.h>
#include <sys/errno.h>

namespace surface6 {
constexpr char wifiOwner[] = "airportd", awdlOwner[] = "wifip2pd"; // k27 compares one name, not a list.
constexpr unsigned scanRecordBytes = 0x8e8;
constexpr unsigned scanHeaderBytes = 0x8c;
constexpr unsigned scanLimit = 128;  // upper bound of the radio's exported UI cache
constexpr unsigned scanEnd = 5;      // Apple80211 expects the raw errno, including for an empty list.
static_assert(EIO == scanEnd, "Apple80211 list terminator");

struct WifiScanBridge {
    int (*read)(unsigned &position, void *data, unsigned length);
    unsigned opened, selected, dispatched, fallback, rejected, lastError;
    unsigned requests, records, lists, empty, longest, skipped, faults, lastFault;
    unsigned updates, done, eventError, joins, accepted, linked, lost, outcome;

    static void add(unsigned &v) { __atomic_fetch_add(&v, 1u, __ATOMIC_RELAXED); }
    static void put(unsigned &v, unsigned x) { __atomic_store_n(&v, x, __ATOMIC_RELAXED); }
    static unsigned get(const unsigned &v) { return __atomic_load_n(&v, __ATOMIC_RELAXED); }
    static uint64_t pair(const unsigned &lo, const unsigned &hi)
    {
        return get(lo) | (uint64_t(get(hi)) << 32);
    }
    void reject(unsigned rc) { add(rejected); put(lastError, rc); }
    void fault(unsigned rc) { add(faults); put(lastFault, rc); }
    void finish(unsigned count)
    {
        if (!count) { add(empty); return; }
        unsigned high = get(longest);
        while (high < count && !__atomic_compare_exchange_n(&longest, &high, count, false,
                                                            __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
        add(lists);
    }

    // Each call is bounded even when all entries are stale. An unexpected
    // lookup failure is a retryable error, never a successful end of list.
    template<class Lookup, class Stale>
    int next(unsigned &position, int count, Lookup lookup, Stale stale)
    {
        if (count < 0 || unsigned(count) > scanLimit || position > scanLimit)
            return EINVAL;
        while (position < unsigned(count)) {
            if (lookup(position)) return EAGAIN;
            ++position;
            if (!stale()) return 0;
            add(skipped);
        }
        position = 0;
        return scanEnd;
    }
    // BSD KEV_IEEE80211: event 15 publishes new results, 10 completes
    // a request. Event 11 here is COUNTRY_CODE_CHANGED, not GET 11.
    template<class Post> void notify(bool fresh, Post post)
    {
        if (fresh) {
            int rc = post(15);
            if (rc) put(eventError, unsigned(rc)); else add(updates);
        }
        int rc = post(10);
        if (rc) put(eventError, unsigned(rc)); else add(done);
    }
};

// One cursor per open connection. A notification, another reader or a failed
// descriptor copy must not rewind or consume a caller's next result.
struct WifiScanCursor {
    unsigned position = 0, served = 0;
    void reset() { position = served = 0; }

    template<class Copy> int deliver(WifiScanBridge &b, void *data, unsigned length,
                                     unsigned room, Copy copy)
    {
        if (!data || length < scanHeaderBytes || !b.read) { b.fault(EINVAL); return EINVAL; }
        const unsigned bytes = length < scanRecordBytes ? length : scanRecordBytes;
        if (room < bytes) { b.fault(EMSGSIZE); return EMSGSIZE; }
        unsigned index = position;
        const int rc = b.read(index, data, bytes);
        if (rc == scanEnd) { b.finish(served); reset(); return scanEnd; }
        if (rc) { b.fault(rc); return rc; }
        if (index <= position || index > scanLimit) { b.fault(EINVAL); return EINVAL; }
        const int err = copy(data, bytes);
        if (err) { b.fault(err); return err; }
        position = index;
        ++served;
        b.add(b.records);
        return 0;
    }
};
} // namespace surface6
