// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.20. What one start tells the next of the refresh that follows what is shown (PanelFollow.h): one word on the disk, /private/var/log/surface-follow-VERSION.txt.
//
// Each version proves it once (FollowProof.h), in its first start and as a rule before the desktop is there. Until 27.3-1.1.19 that was done in every start, when it was switched on, and the
// desktop stood for 0.7 seconds; and a machine that was switched off in the first minute of its use had it refused for good.
//
//   trying     the proof is under way, or waits for a moment in which the display has nothing to do. Who finds this proves it again and writes
//   trying2    that it was the second time. Who finds this does not try any more: two machines in a row did not come back from it
//   again      it came back, and something was not as it should be, or there was no such moment: the next start proves it again
//   proven     it may be used
//   using      in use, and not for a minute yet. It is there before the first refresh of another length. Who finds this uses it again and writes
//   using2     that it was the second time in a row. Who finds this does without it for one start, and after ten minutes it is "proven" again. So nobody has to remove anything because the
//              machine was switched off early, and a machine that stands still each time for this very reason comes up all the same
//   ok         it has been used for a minute: nothing is written any more
//   fault NN   the display went wrong while it was in use, NN is the reason (FollowWhy). That alone is for good, until the file is removed or the version is another one
#pragma once
#include "FollowProof.h"
#include <stdint.h>
#include <sys/errno.h>
namespace m7 {
// DISK: read(word) and write(word), 0 or an error; eight characters, filled up with blanks. All by one thread.
template<class Disk> struct FollowNote {
    static constexpr unsigned minute = 600, tenMinutes = 6000, pause = 100;        // in tenths of a second. PAUSE: after a word that the disk did not take
    Disk disk{};
    bool proven = false;        // by this version, and nothing speaks against it in this start
    bool fine = false;          // "ok" is there
    bool open = false;          // "using" is there, by this start
    bool again = false;         // "using" was there, by the last one
    bool skips = false;         // this start does without it, for the last two ended early
    bool second = false;        // the last one did not come back from the proof
    bool noted = false;         // the fault is on the disk
    unsigned used = 0, up = 0, wait = 0;

    // At the start. Fine: it may be used. Off: to be proven, also if the word cannot be read or nobody knows it. Anything else: not in this start, and why.
    unsigned read()
    {
        char word[9] = {};
        if (disk.read(word)) return FollowWhy::Off;             // none yet, or a file that was not written to its end
        if (is(word, "trying2")) return FollowWhy::Noted;
        if (is(word, "using2")) { skips = true; return FollowWhy::Noted; }
        if (is(word, "fault ")) {
            const unsigned why = unsigned(word[6] - '0') * 10 + unsigned(word[7] - '0');
            noted = isFault(why);
            return noted ? why : unsigned(FollowWhy::Off);
        }
        second = is(word, "trying");
        again = is(word, "using");
        fine = is(word, "ok");
        proven = fine || again || is(word, "proven");
        return proven ? FollowWhy::Fine : FollowWhy::Off;
    }
    // Before the proof. FALSE: the word could not be written, and nothing is to be tried.
    bool begin() { return !disk.write(second ? "trying2" : "trying"); }
    // The machine has come back from it.
    void end(unsigned why)
    {
        proven = why == FollowWhy::Fine;
        second = false;
        (void)disk.write(proven ? "proven" : "again");
    }
    // What the display cannot go on with. Refreshes of an odd length are none of these: that can be a processor that came late.
    static bool isFault(unsigned why) { return why == FollowWhy::Latch || why == FollowWhy::Lost || why == FollowWhy::Dry; }
    // Whether a refresh may have another length now: not before the word for it is on the disk.
    bool may() const { return proven && (fine || open); }
    // Ten times a second. ON: in use. WANTED: the switch. WHY: as the driver has it now.
    void tick(bool on, bool wanted, unsigned why)
    {
        if (up < tenMinutes) ++up;
        if (wait) --wait;
        if (isFault(why) && !noted) {
            const char word[9] = {'f', 'a', 'u', 'l', 't', ' ', char('0' + why / 10), char('0' + why % 10), 0};
            proven = false;
            noted = put(word);
            return;
        }
        if (skips && up == tenMinutes && put("proven")) skips = false;      // for the next start
        if (!proven || fine) return;
        const bool use = wanted && why == FollowWhy::Fine;
        used += on;
        if (used >= minute) { if (put("ok")) { fine = true; open = false; } return; }
        if (use && !open) open = put(again ? "using2" : "using");
        else if (!use && (open || (again && up == tenMinutes)) && put("proven")) open = again = false;
    }

private:
    bool put(const char *word)
    {
        if (wait) return false;
        if (!disk.write(word)) return true;
        wait = pause;
        return false;
    }
    // WORD begins with WHAT, and goes on with a blank or an end, unless WHAT has one itself.
    static bool is(const char *word, const char *what)
    {
        unsigned n = 0;
        for (; what[n]; ++n) if (word[n] != what[n]) return false;
        return n == 8 || what[n - 1] == ' ' || !word[n] || word[n] == ' ';
    }
};
} // namespace m7
