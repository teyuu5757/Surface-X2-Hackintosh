// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.18. The switch of a driver whose thread looks at intervals: debug.surface_sam_pace, debug.surface_buttons_pace and debug.surface_audio_pace. Each of them shows its counters.
//   0  as until 27.3-1.1.17
//   1  fewer wakeups, without an interrupt; every start begins with it
//   2  with the interrupt where there is one. By root, for this start alone. First the word "step" goes to the disk, /private/var/log/surface-NAME-VERSION.txt, and it becomes "ok" when
//      the switch is read or written again a minute later or more. A start that has ended before leaves "step", and then it is refused until root has removed the file
#pragma once
#include <stdint.h>
#include <sys/errno.h>
#ifdef KERNEL
#include <libkern/libkern.h>
#else
#include <string.h>
#endif

namespace surface6 {
// What the thread has made of level 2.
enum PaceLine : uint32_t { LineUntried, LineOn, LineRefused };

// LEVEL: what is wanted, and the thread looks at it before each rest. LINE: what the thread has done about it. OS: read(word) and write(word) for the note on the disk, pause() for 10 ms, ms().
template<class Os> struct PaceSwitch {
    static constexpr unsigned patience = 300, trialMs = 60000;
    Os os{};
    uint32_t busy = 0;
    bool open = false;              // "step" stands on the disk, by this start
    unsigned since = 0;

    // One at a time: it may wait for the thread.
    bool enter() { return !__atomic_exchange_n(&busy, 1u, __ATOMIC_ACQUIRE); }
    void leave() { __atomic_store_n(&busy, 0u, __ATOMIC_RELEASE); }
    void look() { if (open && os.ms() - since >= trialMs && !os.write("ok")) open = false; }
    int set(uint32_t &level, const uint32_t &line, unsigned to)
    {
        const uint32_t was = __atomic_load_n(&level, __ATOMIC_ACQUIRE);
        if (to != 2 || was == 2) { __atomic_store_n(&level, to, __ATOMIC_RELEASE); return 0; }
        if (!open) {
            char old[9] = {};
            const int err = os.read(old);
            if (!err && !strncmp(old, "step", 4)) return EBUSY;
            if (err && err != ENOENT) return err;
        }
        if (!until(line, true)) return ENXIO;               // the thread has not let go of it since the last time
        if (const int err = os.write("step")) return err;
        open = true;
        since = os.ms();
        __atomic_store_n(&level, 2u, __ATOMIC_RELEASE);
        if (until(line, false) && __atomic_load_n(&line, __ATOMIC_ACQUIRE) == LineOn) return 0;
        // Should the thread still come to it, the level tells it at its next turn to let go again.
        __atomic_store_n(&level, was, __ATOMIC_RELEASE);
        return ENXIO;
    }
private:
    bool until(const uint32_t &line, bool untried)
    {
        for (unsigned i = 0; i < patience; ++i, os.pause()) if ((__atomic_load_n(&line, __ATOMIC_ACQUIRE) == LineUntried) == untried) return true;
        return false;
    }
};
} // namespace surface6

#ifdef KERNEL
#include <IOKit/IOLib.h>
#include <sys/sysctl.h>
#include "DataNote.h"
#include "Timeline.h"

SYSCTL_DECL(_debug);
namespace surface6 {
struct PaceOs {
    const char *note = "";
    int read(char (&word)[DataNote::size + 1]) { return DataNote::read(note, word); }
    int write(const char *word) { return DataNote::write(note, word); }
    static void pause() { IOSleep(10); }
    static unsigned ms() { return uptimeMs(); }
};
// TOP: the highest level there is. FILL(text, room) writes the counters.
template<class Fill> int servePace(struct sysctl_req *req, PaceSwitch<PaceOs> &keeper, uint32_t &level, const uint32_t &line, unsigned top, Fill fill)
{
    if (!keeper.enter()) return EBUSY;
    keeper.look();
    int err = 0;
    if (req->newptr) {
        char word[4]{};
        if (!req->newlen || req->newlen >= sizeof(word)) err = EINVAL;
        if (!err) err = SYSCTL_IN(req, word, req->newlen);
        if (!err && (unsigned(word[0] - '0') > top || word[1])) err = EINVAL;
        if (!err) err = keeper.set(level, line, unsigned(word[0] - '0'));
    }
    keeper.leave();
    if (err) return err;
    char text[512];
    int n = snprintf(text, sizeof(text), "v=1 level=%u line=%u at=%u ", __atomic_load_n(&level, __ATOMIC_ACQUIRE), __atomic_load_n(&line, __ATOMIC_ACQUIRE), uptimeMs());
    n += fill(text + n, sizeof(text) - size_t(n));
    return SYSCTL_OUT(req, text, size_t(n) + 1);
}
} // namespace surface6
#endif
