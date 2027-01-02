// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The note of something that is being tried, and the end of the system in order (platform/TrialNote.h).
#undef NDEBUG
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <string>
typedef int IOReturn;
typedef uint32_t UInt32;
typedef size_t vm_size_t;
enum : UInt32 { kIOReturnSuccess = 0, kIOMessageSystemPagingOff = 0xe0000255, kIOMessageSystemWillPowerOff = 0xe0000250, kIOMessageSystemWillRestart = 0xe0000310, kIOMessageSystemWillSleep = 0xe0000280 };
struct IOLock { bool held; } static lock;
static bool noLock, noDomain;
struct IOService { static bool getPMRootDomain() { return !noDomain; } };
static IOLock *IOLockAlloc() { return noLock ? nullptr : &lock; }
static void IOLockLock(IOLock *l) { assert(!l->held); l->held = true; }
static void IOLockUnlock(IOLock *l) { assert(l->held); l->held = false; }
static IOReturn (*hears)(void *, void *, UInt32, IOService *, void *, vm_size_t);
static void *who;
static unsigned asked;
static void *registerPrioritySleepWakeInterest(decltype(hears) h, void *w, void *) { hears = h; who = w; ++asked; return &who; }
#include "../../platform/TrialNote.h"
static std::string file;
static int fails;
struct Note { static int write(const char *n, const char *w) { assert(!std::string(n).compare("a")); if (fails) return fails; file = w; return 0; } };
using Trial = surface6::TrialNoteOf<Note>;
static void tell(UInt32 m) { assert(hears(who, nullptr, m, nullptr, nullptr, 0) == kIOReturnSuccess && !lock.held); }

int main()
{
    {   // In order: what was expected last, once, and nothing after it.
        static Trial t{};
        t.begin("a"); t.begin("a");
        assert(asked == 1 && !t.put("step") && file == "step");
        t.expect("ok");
        for (const UInt32 m : {kIOMessageSystemWillSleep, kIOMessageSystemWillRestart, kIOMessageSystemWillPowerOff}) tell(m);
        assert(file == "step");
        tell(kIOMessageSystemPagingOff);
        assert(file == "ok" && t.put("step2") == ESHUTDOWN && file == "ok");
        t.expect("other");
        tell(kIOMessageSystemPagingOff);
        assert(file == "ok");
    }
    {   // Another step takes the expectation back; so does whoever gives up. A word that could not be written does not.
        static Trial t{};
        t.begin("a");
        t.put("one"); t.expect("ok"); t.put("two");
        tell(kIOMessageSystemPagingOff);
        assert(file == "two");
        static Trial u{};
        u.begin("a");
        u.put("one"); u.expect("ok"); u.expect(nullptr);
        tell(kIOMessageSystemPagingOff);
        assert(file == "one");
        static Trial v{};
        v.begin("a");
        v.put("one"); v.expect("ok");
        fails = EIO; assert(v.put("two") == EIO); fails = 0;
        tell(kIOMessageSystemPagingOff);
        assert(file == "ok");
    }
    {   // Without a lock, or a root domain to hear from, it is a note as before.
        asked = 0; noLock = true;
        static Trial t{};
        t.begin("a");
        assert(!asked && !t.put("one") && file == "one"); t.expect("ok"); assert(!t.put("two") && file == "two");
        noLock = false; noDomain = true;
        static Trial u{};
        u.begin("a");
        assert(!asked && !u.put("three") && file == "three"); u.expect("ok"); assert(!u.put("four") && file == "four");
    }
    puts("PASS the note of a trial");
}
