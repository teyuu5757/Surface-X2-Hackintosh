// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The chip's energy counters (EnergyMeter.h) for everybody to read. Off after every start: nothing of them is mapped or read until root turns it on.
//
//   sysctl debug.surface_power=1           on. The first time each single read is written down before it is done
//   sysctl debug.surface_power             milliwatts between this look and the one before; at most one look a second, and none while nobody asks
//   sysctl debug.surface_power=0           off, and the windows are closed
//
// The step is in /private/var/log/surface-power-VERSION.txt, on the disk and not only on its way there: if the machine ends by it, the file has the address. "idle": it went well.
// What could not be written down is not read.
#pragma once
#include <IOKit/IOLocks.h>
#include <kern/clock.h>
#include <sys/sysctl.h>
#include "DataNote.h"
#include "EnergyMeter.h"
#include "Version.h"
#include "Window.h"

namespace surface6 {
// Zero is right for all of it, but for the lock.
struct EnergyBoard {
    static constexpr const char *note = "surface-power-" SURFACE_VERSION ".txt";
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
    bool next(uint64_t address)
    {
        char word[16];
        snprintf(word, sizeof(word), "%llx", static_cast<unsigned long long>(address));
        return !DataNote::write(note, word);
    }
    uint64_t us()
    {
        uint64_t ns;
        absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
        return ns / 1000;
    }
    bool turn(bool on)
    {
        if (!on) { meter.end(*this); return true; }
        if (meter.on) return true;
        const bool fine = meter.begin(*this);
        (void)DataNote::write(note, "idle");
        return fine;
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
        const bool fine = !word[0] || board->turn(word[0] == '1');
        board->meter.look(*board);
        const int n = board->meter.print(board->text, sizeof(board->text));
        err = SYSCTL_OUT(req, board->text, size_t(n) + 1);
        IOLockUnlock(board->guard);
        return err ? err : fine ? 0 : EIO;
    }
};
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_power, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, EnergySwitch::serve, "A", "Surface: what the chip counts of its energy, in milliwatts (1 on, 0 off)");
} // namespace surface6
