// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The platform driver's part of the system cache (SystemCache.h): the registers, the lock, and a switch for root.
//
//   sysctl debug.surface_cache="look 12"   how large share 12 is and whether it is on; nothing is changed
//   sysctl debug.surface_cache="on 1"      the processors' share is set up and turned on, if the start has left it off. There is no way to turn it off before a restart
//   sysctl debug.surface_cache             what came of the last one
//
// The shares are turned on by those whom they serve: the processors' since 27.3-1.0.19 by drivers/cpu/ProcessorCache.h, the GPU's and the sound's by their drivers. This is for
// looking, and for a start that had surface_cpu_cache=0. Before a register is touched here the step is in /private/var/log/surface-cache-VERSION.txt, on the disk and not only on its way there:
// if the machine ends by it, the file says at what. A step that could not be written down is not done. The shares of the sound and the GPU are only to be looked at here; their
// drivers ask for them by themselves (PlatformClient::cache).
#pragma once
#include <sys/sysctl.h>
#include "DataNote.h"
#include "SystemCache.h"
#include "Version.h"
#include "Window.h"

namespace surface6 {
// Zero is right for all of it.
struct CacheBoard {
    using Cache = SystemCache<CacheBoard>;
    IOLock *guard;
    Window windows[3];
    Cache cache;
    bool open()
    {
        for (unsigned i = 0; i < Cache::Windows; ++i) if (!windows[i].data && !windows[i].open(Cache::places[i], Cache::bytes, i == Cache::All)) { windows[i].close(); return false; }
        return true;
    }
    uint32_t get(unsigned window, uint32_t at) { return windows[window].get(at); }
    void set(unsigned window, uint32_t at, uint32_t value) { windows[window].set(at, value); __asm__ volatile("dsb sy" ::: "memory"); }
    void pause() { IODelay(5); }
    void lock() { IOLockLock(guard); }
    void unlock() { IOLockUnlock(guard); }
    void ask(CacheAsk &a) { cache.ask(*this, a); }
};
struct CacheSwitch {
    static constexpr const char *note = "surface-cache-" SURFACE_VERSION ".txt";
    static inline CacheBoard *board = nullptr;
    static inline char answer[120] = "nothing was asked here yet. \"look 1\": the processors' share, 9: the GPU's, 12: the sound's";
    // The place of each register that is about to be written, or the number that is looked at, in the eight characters of a note.
    static bool next(void *, uint32_t at, uint32_t)
    {
        char word[16];
        snprintf(word, sizeof(word), "w %x", at);
        return !DataNote::write(note, word);
    }
    static int step(CacheAsk &a, unsigned what)
    {
        char word[16];
        snprintf(word, sizeof(word), "look %u", a.number);
        if (const int err = what == CacheAsk::Look ? DataNote::write(note, word) : 0) return err;
        a.what = what;
        a.next = next;
        board->ask(a);
        return 0;
    }
    static int take(const char *text)
    {
        const bool on = !strncmp(text, "on ", 3), look = !strncmp(text, "look ", 5);
        const char *digits = text + (on ? 3 : 5);
        CacheAsk a{};
        unsigned n = 0;
        for (; (on || look) && *digits >= '0' && *digits <= '9' && n < 2; ++digits, ++n) a.number = a.number * 10 + unsigned(*digits - '0');
        if (!n || *digits || (on && a.number != 1)) return EINVAL;
        int err = step(a, CacheAsk::Look);
        if (!err && on && !a.why) err = step(a, CacheAsk::SetUp);
        if (!err && on && !a.why) err = step(a, CacheAsk::On);
        if (!err) err = DataNote::write(note, "idle");
        snprintf(answer, sizeof(answer), "%s: size=%x state=%x why=%u note=%d", text, a.size, a.state, a.why, err);
        return err;
    }
    static int serve(struct sysctl_oid *, void *, int, struct sysctl_req *req)
    {
        char word[16]{};
        int err = SYSCTL_OUT(req, answer, strlen(answer) + 1);
        if (err || !req->newptr) return err;
        if (!board) return ENXIO;
        if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
        if ((err = SYSCTL_IN(req, word, req->newlen))) return err;
        return take(word);
    }
};
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_cache, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, CacheSwitch::serve, "A", "Surface: the shares of the system cache (look N, on 1)");
} // namespace surface6
