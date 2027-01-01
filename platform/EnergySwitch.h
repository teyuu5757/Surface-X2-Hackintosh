// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The chip's energy counters (EnergyMeter.h) for everybody to read. Off after every start: nothing of them is mapped or read until somebody turns it on. Reading the name does not.
//
//   sysctl debug.surface_power=1           on. By root with each single read written down before it is done; by others only once that has gone through, on any day before
//   sysctl debug.surface_power             milliwatts between this look and the one before; at most one look a second, and none while nobody asks
//   sysctl debug.surface_power=0           off, and the windows are closed; by root
//
// The step is in /private/var/log/surface-power.txt, on the disk and not only on its way there: if the machine ends by it, the file has the address, or "again" where it was not
// root. "fine 1": all went through, which is the mark for the others. "none": there is nothing to read. What could not be written down is not read.
#pragma once
#include <IOKit/IOLocks.h>
#include <kern/clock.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include "DataNote.h"
#include "EnergyMeter.h"
#include "Window.h"

namespace surface6 {
static_assert(EnergyMeter::letters == DataNote::size, "a word of a note");
// Zero is right for all of it, but for the lock.
struct EnergyBoard {
    static constexpr const char *file = "surface-power.txt";
    IOLock *guard;
    Window windows[EnergyMeter::Blocks];
    EnergyMeter meter;
    char text[EnergyMeter::room];

    // For reading only. With pages of 16 KB the mapping shows the block's neighbours too; as a device's they are not read unless somebody asks, and nobody does.
    bool open(unsigned block)
    {
        if (windows[block].open(EnergyMeter::places[block], EnergyMeter::bytes)) return true;
        windows[block].close();
        return false;
    }
    void close() { for (auto &w : windows) w.close(); }
    uint32_t get(unsigned block, uint32_t at) { const uint32_t v = windows[block].get(at); __asm__ volatile("dsb sy" ::: "memory"); return v; }
    bool note(const char *word) { return !DataNote::write(file, word); }
    bool recall(char (&word)[EnergyMeter::letters + 1]) { return !DataNote::read(file, word); }
    uint64_t us()
    {
        uint64_t ns;
        absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
        return ns / 1000;
    }
};
struct EnergySwitch {
    static inline EnergyBoard *board = nullptr;
    static int serve(struct sysctl_oid *, void *, int, struct sysctl_req *req)
    {
        if (!board) return ENXIO;
        char word[3]{};
        int err;
        if (req->newptr) {
            if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
            if ((err = SYSCTL_IN(req, word, req->newlen))) return err;
            if ((word[0] != '0' && word[0] != '1') || word[1]) return EINVAL;
        }
        IOLockLock(board->guard);
        const unsigned answer = word[0] ? board->meter.turn(*board, word[0] == '1', !proc_suser(current_proc())) : EnergyMeter::Done;
        board->meter.look(*board);
        const int n = board->meter.print(board->text, sizeof(board->text));
        err = SYSCTL_OUT(req, board->text, size_t(n) + 1);
        IOLockUnlock(board->guard);
        return err ? err : answer == EnergyMeter::Done ? 0 : answer == EnergyMeter::NotAllowed ? EPERM : EIO;
    }
};
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_power, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED, nullptr, 0, EnergySwitch::serve, "A", "Surface: what the chip counts of its energy, in milliwatts (1 on, 0 off)");
} // namespace surface6
