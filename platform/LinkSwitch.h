// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// How much the links to the disk and to the Wi-Fi card rest (LinkSleep.h), for root to ask. Nothing is mapped or read until then, nor afterwards.
//
//   sysctl debug.surface_links=disk      looks for some twenty seconds and comes back then; likewise =radio. A signal (Control-C) ends it
//   sysctl debug.surface_links           what was found the last time; that reads no register
//
// Before the first look into each page its word goes to the disk, /private/var/log/surface-links.txt: "disk3" is the page LinkSleep::Wrapper of the disk's port, "disk5x" the upper part of the
// device's configuration space. "fine": it came to its end.
// Anything else there refuses the next question, until root has removed the file.
#pragma once
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <kern/clock.h>
#include <sys/sysctl.h>
#include "DataNote.h"
#include "LinkSleep.h"
#include "Window.h"

namespace surface6 {
static_assert(LinkSleep::letters == DataNote::size, "a word of a note");
// Zero is right for all of it, but for the lock.
struct LinkBoard {
    static constexpr const char *file = "surface-links.txt";
    IOLock *guard;
    bool busy, interrupted;
    Window windows[LinkSleep::Pages];
    LinkSleep link;
    char text[LinkSleep::room];

    // For reading only.
    bool open(unsigned page, uint64_t address)
    {
        if (windows[page].open(address, LinkSleep::bytes)) return true;
        windows[page].close();
        return false;
    }
    void close() { for (auto &w : windows) w.close(); }
    uint32_t get(unsigned page, unsigned at) { const uint32_t v = windows[page].get(at); __asm__ volatile("dsb sy" ::: "memory"); return v; }
    bool note(const char *word) { return !DataNote::write(file, word); }
    bool recall(char (&word)[LinkSleep::letters + 1]) { return !DataNote::read(file, word); }
    uint64_t us()
    {
        uint64_t ns;
        absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
        return ns / 1000;
    }
    // Nobody wakes it; only the time or a signal ends it.
    void rest(unsigned ms)
    {
        AbsoluteTime until;
        clock_interval_to_deadline(ms, kMillisecondScale, &until);
        IOLockLock(guard);
        if (IOLockSleepDeadline(guard, &interrupted, until, THREAD_ABORTSAFE) == THREAD_INTERRUPTED) interrupted = true;
        IOLockUnlock(guard);
    }
    bool leave() const { return interrupted; }
};
struct LinkSwitch {
    static inline LinkBoard *board = nullptr;
    static int serve(struct sysctl_oid *, void *, int, struct sysctl_req *req)
    {
        if (!board) return ENXIO;
        char word[8]{};
        unsigned which = LinkSleep::ports;
        int err;
        if (req->newptr) {
            if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
            if ((err = SYSCTL_IN(req, word, req->newlen))) return err;
            for (which = 0; which < LinkSleep::ports && strncmp(word, LinkSleep::places[which].name, sizeof(word)); ++which) {}
            if (which == LinkSleep::ports) return EINVAL;
        }
        IOLockLock(board->guard);
        if (board->busy) { IOLockUnlock(board->guard); return EBUSY; }
        if (which < LinkSleep::ports) {
            board->busy = true;
            board->interrupted = false;
            IOLockUnlock(board->guard);
            (void)board->link.run(*board, which);
            IOLockLock(board->guard);
            board->close();
            board->busy = false;
        }
        const int n = board->link.say(snprintf, board->text, sizeof(board->text));
        err = SYSCTL_OUT(req, board->text, size_t(n) + 1);
        IOLockUnlock(board->guard);
        return err;
    }
};
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_links, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, LinkSwitch::serve, "A", "Surface: how much the links to the disk and the Wi-Fi card rest (write disk or radio)");
} // namespace surface6
