// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/display/FollowNote.h over many starts: each version proves the variable refresh once, whoever switches the machine off early keeps it, a machine that stands still because of it comes up
// without it, and only a fault of the display ends it for good.
#undef NDEBUG
#include "../../drivers/display/FollowNote.h"
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
using namespace m7;

static std::string disk;                            // "" for no file
static int readFails, writeFails;
static unsigned asked;                              // how often a word was to be written
static std::vector<std::string> writes;
struct Disk {
    static int read(char (&word)[9])
    {
        if (readFails) return readFails;
        if (disk.empty()) return ENOENT;
        for (unsigned i = 0; i < 8; ++i) word[i] = i < disk.size() ? disk[i] : ' ';        // as DataNote.h fills it up
        word[8] = 0;
        return 0;
    }
    static int write(const char *word) { ++asked; if (writeFails) return writeFails; disk = word; assert(disk.size() <= 8); writes.push_back(disk); return 0; }
};
using Note = FollowNote<Disk>;
constexpr unsigned Dead = ~0u;                      // the machine does not come back

// One start, as RateDriver.h and SurfaceDisplay.cpp have it.
struct Start {
    Note n{};
    unsigned why, proofs = 0;
    bool used = false, dead = false;
    explicit Start(unsigned proof = FollowWhy::Fine)
    {
        writes.clear();
        why = n.read();
        if (why == FollowWhy::Off) prove(proof);
    }
    void prove(unsigned proof)
    {
        if (!n.begin()) { why = FollowWhy::NoDisk; return; }
        ++proofs;
        assert(disk == "trying" || disk == "trying2");
        if (proof == Dead) { dead = true; return; }
        n.end(why = proof);
    }
    // SECONDS with the switch at WANTED. FAULT: what the display says in the middle of it. DARK: the display is off, and nothing is used.
    Start &run(bool wanted, double seconds, unsigned fault = 0, bool dark = false)
    {
        const unsigned tenths = unsigned(seconds * 10 + .5);
        for (unsigned i = 0; i < tenths && !dead; ++i) {
            const bool on = wanted && !dark && why == FollowWhy::Fine && n.may();
            if (on) assert(disk == "using" || disk == "using2" || disk == "ok");        // never without a word
            used |= on;
            n.tick(on, wanted, why);
            if (fault && on && i >= tenths / 2) { why = fault; fault = 0; }
        }
        return *this;
    }
    unsigned words() const { return unsigned(writes.size()); }
};
static void fresh(const char *word = "") { disk = word; readFails = writeFails = 0; }

int main()
{
    // Off: proven once, in the first start, and never a word again.
    fresh();
    { Start s; s.run(false, 300); assert(s.proofs == 1 && !s.used && s.words() == 2 && disk == "proven"); }
    for (int i = 0; i < 5; ++i) { Start s; s.run(false, 1000); assert(!s.proofs && !s.words() && s.why == FollowWhy::Fine); }
    // On: a minute of use, and that was it. Darkness and the time in which it is off do not count, and leave the word where it is.
    { Start s; s.run(true, 59); assert(s.used && disk == "using" && s.words() == 1); s.run(true, 100, 0, true); assert(disk == "using"); s.run(true, 2); assert(disk == "ok" && s.words() == 2); }
    for (int i = 0; i < 5; ++i) { Start s; s.run(true, 1 + 30 * i); assert(s.used && !s.words()); }
    // Switched on and off in turns, as the measurement does it: each time with its word, and after a minute in all with none.
    fresh("proven");
    {
        Start s;
        for (int i = 0; i < 9; ++i) { s.run(true, 6); assert(disk == "using"); s.run(false, 6); assert(disk == "proven"); }
        s.run(true, 12);
        assert(disk == "ok" && s.words() == 20);
        const unsigned had = s.words();
        s.run(false, 6).run(true, 6).run(false, 6);
        assert(s.words() == had);
    }

    // Switched off by the user in the first minute, again and again: two starts with it, one without, and that one only has to stay up for ten minutes. Nothing is ever to be removed by hand.
    fresh("proven");
    for (int round = 0; round < 4; ++round) {
        { Start s; s.run(true, 20); assert(s.used && disk == "using"); }
        { Start s; s.run(true, 20); assert(s.used && disk == "using2" && s.words() == 1); }
        { Start s; s.run(true, 20); assert(!s.used && s.why == FollowWhy::Noted && !s.words() && disk == "using2"); }
        { Start s; s.run(true, 601); assert(!s.used && disk == "proven"); }
    }
    // An early end is forgotten by a start that goes well, also when nothing is used in it, and by one in which it is used for a minute.
    fresh("using");
    { Start s; s.run(false, 599); assert(disk == "using"); s.run(false, 2); assert(disk == "proven"); }
    fresh("using");
    { Start s; s.run(true, 62); assert(disk == "ok" && writes[0] == "using2"); }

    // The machine stands still at the very first refresh of another length, each time: two such starts, and the third one comes up.
    fresh("proven");
    for (int i = 0; i < 3; ++i) { Start s; s.run(true, 1); assert(s.used == (i < 2)); }
    // It does not come back from the proof: twice, and then not again with this version. Somebody who switches the machine off in that moment has another chance.
    fresh();
    { Start s(Dead); assert(s.dead && disk == "trying"); }
    { Start s(Dead); assert(s.dead && disk == "trying2"); }
    for (int i = 0; i < 3; ++i) { Start s; s.run(true, 700); assert(!s.proofs && !s.used && !s.words() && s.why == FollowWhy::Noted && disk == "trying2"); }
    fresh("trying");
    { Start s; s.run(true, 61); assert(s.proofs == 1 && disk == "ok"); }
    // It comes back and says no, or there was no moment for it: the next start proves it again, and so does this one if it is asked to.
    for (unsigned no : {unsigned(FollowWhy::Length), unsigned(FollowWhy::Busy), unsigned(FollowWhy::Cut)}) {
        fresh();
        { Start s(no); s.run(true, 100); assert(!s.used && s.why == no && disk == "again" && s.words() == 2); }
        { Start s; s.run(true, 100); assert(s.used && s.proofs == 1 && disk == "ok"); }
        fresh();
        { Start s(no); s.prove(FollowWhy::Fine); s.run(true, 100); assert(s.used && disk == "ok"); }
    }

    // A fault of the display while it is in use: in no later start, each says why, and one word is enough. In the first minute and after it. What is none is over with the start.
    for (const char *before : {"proven", "using", "ok"}) for (unsigned why = 2; why <= FollowWhy::NoDisk; ++why) {
        fresh(before);
        const bool fault = why == FollowWhy::Latch || why == FollowWhy::Lost || why == FollowWhy::Dry;
        { Start s; s.run(true, 20, why); assert(s.used && s.why == why && Note::isFault(why) == fault && (disk.compare(0, 6, "fault ") == 0) == fault); if (!fault) assert(disk == (*before == 'o' ? "ok" : "proven")); }
        Start next;
        next.run(true, 700);
        assert(next.used == !fault && !next.proofs && (fault ? next.why == why && !next.words() : next.why == FollowWhy::Fine));
    }

    // The disk. Without a word nothing is tried and nothing is used; one that it does not take is written later, and not ten times a second.
    fresh();
    writeFails = EIO;
    { Start s; s.run(true, 100); assert(!s.proofs && !s.used && s.why == FollowWhy::NoDisk); }
    fresh("proven");
    {
        Start s;
        writeFails = EIO;
        asked = 0;
        s.run(true, 100);
        assert(!s.used && disk == "proven" && asked == 10);
        writeFails = 0;
        s.run(true, 11);
        assert(s.used && disk == "using");
        writeFails = EIO;
        s.run(true, 100, FollowWhy::Lost);
        assert(disk == "using" && !s.n.may());
        writeFails = 0;
        s.run(true, 11);
        assert(disk == "fault 10" && s.words() == 2);
    }
    static_assert(FollowWhy::Lost == 10 && FollowWhy::NoDisk < 100, "two digits");
    fresh("ok");
    readFails = EIO;                                                    // a file that was not written to its end: proven anew
    { Start s; assert(s.proofs == 1 && disk == "proven"); }
    for (const char *odd : {"?", "usi", "using3", "okay", "provenly", "fault", "faults", "again", "fault 00", "fault 13", "fault 99", "fault xy", "fault 1"}) {
        fresh(odd);
        Note n;
        assert(n.read() == FollowWhy::Off && !n.proven && !n.noted);
    }
    puts("PASS the word of the variable refresh: proven once by a version, kept by whoever switches off early, ended by a fault of the display");
}
