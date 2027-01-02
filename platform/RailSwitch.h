// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// RailLook.h for root to ask. Nothing is mapped or read until then, nor afterwards.
//
//   sudo sysctl debug.surface_rails=look     reads the power chips once, some tenths of a second, and says what it found
//   sysctl debug.surface_rails               the same again; that reads no register
//
// Before the first read of each chip its word is on the disk, /private/var/log/surface-rails.txt: "chip 01" is bus 0, chip 1. "fine": it came to its end. Anything else there
// refuses the next question, until root has removed the file.
#pragma once
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <sys/sysctl.h>
#include "DataNote.h"
#include "PmicBus.h"
#include "RailLook.h"
#include "Timeline.h"

SYSCTL_DECL(_debug);
namespace surface6 {
struct RailBoard : PmicBus {
    static constexpr const char *file = "surface-rails.txt";
    using Look = RailLook<RailBoard>;
    static_assert(Look::letters == DataNote::size, "a word of a note");
    Look look;
    char text[Look::room];
    bool note(const char *word) { return !DataNote::write(file, word); }
};
struct RailSwitch {
    static inline IOLock *guard = nullptr;
    static inline RailBoard *board = nullptr;       // from the first question on
    static int serve(struct sysctl_oid *, void *, int, struct sysctl_req *req)
    {
        char word[8]{};
        int err = 0;
        if (!guard) return ENXIO;
        if (req->newptr) {
            if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
            if ((err = SYSCTL_IN(req, word, req->newlen))) return err;
            if (strncmp(word, "look", sizeof(word))) return EINVAL;
        }
        IOLockLock(guard);
        if (word[0]) {
            char old[DataNote::size + 1];
            if (!DataNote::read(RailBoard::file, old) && strncmp(old, "fine", 4)) err = EBUSY;      // it has ended a start here
            if (!err && !board && !(board = IONew(RailBoard, 1))) err = ENOMEM;
            if (!err) {
                bzero(static_cast<void *>(board), sizeof(*board));
                if (!board->open()) err = ENXIO;
                else {
                    const uint64_t from = uptimeUs();
                    (void)board->look.run(*board);
                    board->look.took = unsigned(uptimeUs() - from);
                    (void)board->look.say(snprintf, board->text, sizeof(board->text));
                }
                board->close();
            }
        }
        if (!err) err = SYSCTL_OUT(req, board ? board->text : "v=1 not asked", board ? strlen(board->text) + 1 : 14);
        IOLockUnlock(guard);
        return err;
    }
};
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_rails, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, RailSwitch::serve, "A", "Surface: which supplies of the power chips are on (write look)");
} // namespace surface6
