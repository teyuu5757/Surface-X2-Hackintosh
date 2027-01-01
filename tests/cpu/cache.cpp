// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The processors' share of the system cache at the start (drivers/cpu/ProcessorCache.h): what is asked, in which order, and when nothing is.
#undef NDEBUG
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include "../../drivers/cpu/ProcessorCache.h"

static std::string trail, file;
static bool full, gone;                 // the disk takes no word; there is no platform driver
static unsigned refuse, with;           // at which question the platform driver refuses, and why
struct Note {
    static constexpr unsigned size = 8;
    static int read(const char *, char (&w)[size + 1]) { if (file.empty()) return ENOENT; snprintf(w, sizeof w, "%-8s", file.c_str()); return 0; }
    static int write(const char *, const char *t) { if (full) return EIO; file = t; trail += std::string(t) + " "; return 0; }
};
struct Client {
    bool lookCache(unsigned n, surface6::CacheAsk &a) const { return ask("look ", n, a, 1); }
    bool changeCache(surface6::CacheAsk::What w, unsigned n, surface6::CacheAsk &a) const { assert(w == surface6::CacheAsk::SetUp || w == surface6::CacheAsk::On); return ask(w == surface6::CacheAsk::SetUp ? "set " : "turn ", n, a, w == surface6::CacheAsk::SetUp ? 2 : 3); }
    static bool ask(const char *what, unsigned n, surface6::CacheAsk &a, unsigned step)
    {
        assert(n == 1 && !a.next && file == "on");      // never without the word on the disk
        trail += what;
        if (gone) return false;
        a.why = refuse == step ? with : 0;
        a.size = step > 1 && !a.why ? 0x2800 : 0;
        a.state = step == 3 && !a.why ? 1 : 2;
        return true;
    }
};
static surface6::ProcessorCache start(const char *before, bool wanted = true)
{
    trail.clear();
    file = before;
    surface6::ProcessorCache c;
    memset(&c, 0xa5, sizeof c);
    c.begin<Note>(Client{}, "note", wanted);
    return c;
}
int main()
{
    using P = surface6::ProcessorCache;
    for (const char *before : {"", "ok"}) {
        const P c = start(before);
        assert(trail == "on look set turn ok " && !c.why && c.size == 0x2800 && c.state == 1);
    }
    // The start before this one ended in the middle of it.
    P c = start("on");
    assert(trail.empty() && c.why == P::EndedHere && !c.size && !c.state && file == "on");
    c = start("ok", false);
    assert(trail.empty() && c.why == P::LeftOff);
    full = true;
    c = start("");
    assert(trail.empty() && c.why == P::NoNote);
    full = false;
    gone = true;
    c = start("");
    assert(trail == "on look ok " && c.why == P::NoPlatform);
    gone = false;
    // A refusal ends it, and the next start may try again: the machine is still there.
    const char *const trails[] = {"on look ok ", "on look set ok ", "on look set turn ok "};
    for (refuse = 1; refuse <= 3; ++refuse) {
        with = 2 + refuse;
        c = start("");
        assert(trail == trails[refuse - 1] && c.why == with && file == "ok");
    }
    puts("the processors' share of the system cache: on with the word on the disk first, never after a start that ended there");
}
