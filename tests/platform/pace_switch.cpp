// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// platform/PaceSwitch.h: the word on the disk before level 2 and after it, a thread that is slow, refuses or is gone, and two that write at once.
#include "../../platform/PaceSwitch.h"
#include <cassert>
#include <cstdio>
#include <functional>
#include <string>
using namespace surface6;

static std::string disk;                    // "" for no file
static int fails;
static unsigned clock_, waited;
static std::function<void()> thread;        // what the driver's thread does meanwhile
struct Os {
    static int read(char (&word)[9]) { if (disk.empty()) return ENOENT; strncpy(word, disk.c_str(), 8); return 0; }
    static int write(const char *word) { if (fails) return fails; disk = word; return 0; }
    static void pause() { ++waited; clock_ += 10; if (thread) thread(); }
    static unsigned ms() { return clock_; }
};

int main()
{
    uint32_t level = 1, line = LineUntried;
    unsigned seen = 0;                      // the level that the disk had a word for when the thread took the line
    const auto good = [&] {
        if (level == 2 && line == LineUntried) { assert(disk == "step"); ++seen; line = LineOn; }
        else if (level != 2) line = LineUntried;
    };
    thread = good;
    {   // On: "step", and "ok" a minute later. Off and on again meanwhile, and a second writer.
        PaceSwitch<Os> s;
        assert(s.enter() && !s.enter());
        assert(!s.set(level, line, 2) && level == 2 && line == LineOn && seen == 1 && disk == "step");
        assert(!s.set(level, line, 2) && seen == 1);
        clock_ += 59000;
        s.look();
        assert(disk == "step");
        assert(!s.set(level, line, 0) && !level && line == LineOn);              // the thread comes to it later
        assert(!s.set(level, line, 2) && seen == 2 && line == LineOn);           // not before the thread has let go of it
        clock_ += 60000;
        s.look();
        assert(disk == "ok" && !s.open);
        assert(!s.set(level, line, 1) && level == 1);
        Os::pause();
        s.leave();
        assert(s.enter());
    }
    {   // The start ended in it: refused, until the file is gone.
        PaceSwitch<Os> next;
        disk = "step";
        seen = 0;
        assert(next.set(level, line, 2) == EBUSY && level == 1 && !seen && !next.set(level, line, 0) && !next.set(level, line, 1));
        disk = "ok";
        assert(!next.set(level, line, 2) && seen == 1);
        assert(!next.set(level, line, 1));
        Os::pause();
    }
    for (int err : {EIO, EROFS}) {          // no word, no interrupt
        PaceSwitch<Os> s;
        seen = 0;
        disk.clear();
        fails = err;
        assert(s.set(level, line, 2) == err && level == 1 && !seen && !s.open);
        fails = 0;
    }
    {   // The thread is gone, or cannot: the old level comes back. One that is only slow lets go again.
        PaceSwitch<Os> s;
        disk.clear();
        thread = nullptr;
        level = 0;
        waited = 0;
        assert(s.set(level, line, 2) == ENXIO && !level && waited == 300);
        thread = [&] { if (level == 2) line = LineRefused; };
        assert(s.set(level, line, 2) == ENXIO && !level);
        line = LineOn;
        thread = good;
        Os::pause();
        assert(line == LineUntried);
    }
    puts("PASS the switch of a loop's pace: a word on the disk first, one writer at a time, and a thread that does not follow");
}
