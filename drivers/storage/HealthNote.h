// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// "sysctl debug.surface_disk_health": what the internal disk last said of its state (DiskHealth.h), as one line of NAME=NUMBER. Everybody may read it and
// nobody may write it. Reading leaves a wish behind and takes what is there: AGE, in seconds, says from when it is, -1 that there is nothing yet. The disk's
// own thread asks the disk when it has nothing else to do. Who reads waits for nobody, and nobody for who reads. OVER=1: the disk has not answered, or
// said no, or nothing that makes sense, and is not asked again in this start.
#pragma once
#include <IOKit/IOLib.h>
#include <sys/sysctl.h>
#include "../../platform/Timeline.h"
#include "DiskHealth.h"

SYSCTL_DECL(_debug);
namespace surface6 {
struct HealthNote {
    // TURN is odd while the one thread that writes is at it; a reader that has met that looks once more.
    static inline unsigned turn, atMs, wish, over;
    static inline bool known;
    static inline DiskHealth kept;
    static void begin();
    static bool wanted() { return __atomic_load_n(&wish, __ATOMIC_RELAXED); }
    static void asked() { __atomic_store_n(&wish, 0u, __ATOMIC_RELAXED); }
    static void end() { __atomic_store_n(&over, 1u, __ATOMIC_RELAXED); }
    static void say(const DiskHealth &now, unsigned ms)
    {
        __atomic_add_fetch(&turn, 1u, __ATOMIC_ACQ_REL);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        kept = now;
        atMs = ms;
        known = true;
        __atomic_add_fetch(&turn, 1u, __ATOMIC_RELEASE);
    }
    static bool take(DiskHealth &to, unsigned &ms)
    {
        for (unsigned i = 0; i < 8; ++i) {
            const unsigned before = __atomic_load_n(&turn, __ATOMIC_ACQUIRE);
            to = kept;
            ms = atMs;
            const bool is = known;
            __atomic_thread_fence(__ATOMIC_SEQ_CST);
            if (!(before & 1) && __atomic_load_n(&turn, __ATOMIC_ACQUIRE) == before) return is;
        }
        return false;
    }
    static int show(struct sysctl_oid *, void *, int, struct sysctl_req *req)
    {
        DiskHealth h{};
        unsigned ms = 0;
        const bool is = take(h, ms);
        const unsigned none = __atomic_load_n(&over, __ATOMIC_RELAXED);
        if (!none) __atomic_store_n(&wish, 1u, __ATOMIC_RELAXED);
        char text[192];
        if (is) snprintf(text, sizeof(text), "v=1 over=%u age=%u heat=%d worn=%u spare=%u least=%u warning=%u errors=%llu hours=%llu writtenmb=%llu", none,
                         (uptimeMs() - ms) / 1000, h.heat, h.worn, h.spare, h.least, h.warning, (unsigned long long)h.errors, (unsigned long long)h.hours, (unsigned long long)h.megabytes);
        else snprintf(text, sizeof(text), "v=1 over=%u age=-1", none);
        return SYSCTL_OUT(req, text, strlen(text) + 1);
    }
};
} // namespace surface6
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_disk_health, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0, surface6::HealthNote::show, "A", "Surface: the state of the internal disk");
inline void surface6::HealthNote::begin() { sysctl_register_oid(&sysctl__debug_surface_disk_health); }
