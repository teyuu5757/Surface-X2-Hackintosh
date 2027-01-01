// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.0.19. The processors' share of the system cache (platform/SystemCache.h, number 1, 7.5 MiB), on from the start. Linux turns it on at its start, the firmware leaves it
// off. Measured with 27.3-1.0.18, in one start: a load somewhere in 24 MB takes one core 91 ns without it and 45 to 50 with it; beyond 64 MB it makes little difference.
//
// SurfaceCPU asks for it once the Data volume is there and the machine would come back by itself. A word on the disk says that it is about to be done: a start that ended there
// is not repeated by the next one of this version. Nobody turns it off again before a restart. The start argument surface_cpu_cache=0 leaves it off.
#pragma once
#include "../../platform/SystemCache.h"

namespace surface6 {
struct ProcessorCache {
    // The reasons of CacheAsk come first; then these.
    enum Why : unsigned { LeftOff = 16, EndedHere, NoNote, NoPlatform };
    static constexpr unsigned number = 1;
    unsigned why, size, state, lost;                       // LOST: how often it was off after a sleep
    template<class Note, class Client> void begin(const Client &client, const char *note, bool wanted)
    {
        size = state = lost = 0;
        why = wanted ? turnOn<Note>(client, note) : unsigned(LeftOff);
    }
    // The system has slept. Nothing is known to take the share away: Linux's driver does nothing for a sleep. Without it the processors are slower and not wrong, so it is looked
    // at once, and turned on again if it is off. WHY is what came of that.
    template<class Client> void woken(const Client &client)
    {
        CacheAsk a{};
        bool there = client.lookCache(number, a);
        if (there && !a.why && !(a.size && a.state & 1)) {
            ++lost;
            there = client.changeCache(CacheAsk::SetUp, number, a) && (a.why || client.changeCache(CacheAsk::On, number, a));
        }
        size = a.size;
        state = a.state;
        why = there ? a.why : unsigned(NoPlatform);
    }

private:
    template<class Note, class Client> unsigned turnOn(const Client &client, const char *note)
    {
        char word[Note::size + 1]{};
        if (!Note::read(note, word) && word[0] == 'o' && word[1] == 'n') return EndedHere;
        if (Note::write(note, "on")) return NoNote;
        CacheAsk a{};
        const bool there = client.lookCache(number, a) && (a.why || (client.changeCache(CacheAsk::SetUp, number, a) && (a.why || client.changeCache(CacheAsk::On, number, a))));
        size = a.size;
        state = a.state;
        (void)Note::write(note, "ok");
        return there ? a.why : unsigned(NoPlatform);
    }
};
} // namespace surface6
