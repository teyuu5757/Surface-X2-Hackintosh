// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/audio/SoundPace.h: how often the audio processor's thread looks, without sound and with it, and the doorbell under the real sleep (LineWake.h).
#include "../../drivers/audio/SoundPace.h"
#include "../../platform/LineWake.h"
#include <cassert>
#include <cstdio>
#include <deque>
#include <set>
#include <vector>
using namespace surface8;

static struct World *w;
struct Io {
    bool take(void (*)(void *), void *);
    void arm(unsigned ms);
    void cancel();
    bool block();
    void wake();
    void let(bool on);
};
// The doorbells' registers: what rings comes out in order of its number, the smallest first, and only what is allowed.
struct World {
    enum { Ipcc };
    double us = 30000000, due = 0;
    bool deaf = false;                      // no ring is heard any more, though the pieces come
    std::set<uint32_t> allowed, ringing;
    std::deque<double> pieces;              // of sound that the processor will have done
    unsigned done = 0, sleeps = 0, loseEvery = 0, n = 0;
    double worst = 0;
    std::deque<double> waiting;
    bool open = false, armed = false, woken = false;
    surface6::LineWake<Io> wake{};
    uint32_t get(int, uint32_t at)
    {
        assert(at == 0x10);
        for (uint32_t r : ringing) if (allowed.count(r)) return r;
        return ~0u;
    }
    void set(int, uint32_t at, uint32_t v)
    {
        if (at == 0x14) allowed.insert(v); else if (at == 0x18) allowed.erase(v); else { assert(at == 0x1c); ringing.erase(v); }
    }
    void irq() { if (open && get(0, 0x10) != ~0u) { wake.ring(); assert(!open); } }
    void pass(double to)
    {
        while (!woken && !pieces.empty() && pieces.front() <= to) {
            us = us < pieces.front() ? pieces.front() : us;
            waiting.push_back(pieces.front());
            pieces.pop_front();
            if (!deaf && (!loseEvery || ++n % loseEvery)) ringing.insert(3u << 16);
            irq();
        }
        if (!woken && us < to) us = to;
    }
    void step() { for (; !waiting.empty(); waiting.pop_front(), ++done) if (us - waiting.front() > worst) worst = us - waiting.front(); }
};
bool Io::take(void (*)(void *), void *) { return w->open = true; }
void Io::arm(unsigned ms) { assert(!w->armed && ms); w->armed = true; w->woken = false; w->due = w->us + ms * 1125.; }
void Io::cancel() { assert(w->armed); w->armed = false; }
bool Io::block() { assert(w->armed); ++w->sleeps; w->pass(w->due); w->armed = false; const bool out = !w->woken; w->woken = false; w->us += 10; return out; }
void Io::wake() { if (w->armed) w->woken = true; }
void Io::let(bool on) { w->open = on; if (on) w->irq(); }

int main()
{
    // A minute without sound, 14 readings a second: nobody waits for them.
    for (uint32_t level : {0u, 1u, 2u}) {
        SoundPace p;
        p.level = level;
        double ms = 100000;
        for (; ms < 102000;) ms += p.rest(false, false, unsigned(ms));
        const unsigned before = p.looks;
        for (const double end = ms + 60000; ms < end;) { const unsigned r = p.rest(false, false, unsigned(ms)); assert(r == (level ? 100u : 8u)); ms += r + (r < 8 ? r / 8. : 1); }
        const double each = (p.looks - before) / 60.;
        printf("without sound, level %u: %.1f looks a second\n", level, each);
        assert(level ? each < 10 : each > 110);
        // The sensors want something: as before, and for a second after that. Sound: each millisecond.
        assert(p.rest(false, true, unsigned(ms)) == 8 && p.rest(false, false, unsigned(ms) + 999) == 8 && p.rest(false, false, unsigned(ms) + 1000) == (level ? 100 : 8));
        assert(p.rest(true, false, unsigned(ms) + 1100) == 1 && p.rest(false, false, unsigned(ms) + 1101) == 8);
    }
    // Sound: a hundred pieces a second, looked for each millisecond or waited for.
    for (unsigned lose : {0u, 30u}) for (bool line : {false, true}) {
        World one;
        w = &one;
        one.loseEvery = lose;
        one.ringing = {3u << 16 | 2, 19u << 16, 6u << 16 | 5};          // left from the machine's start; two of them allowed, and not ours
        one.allowed = {19u << 16, 6u << 16 | 5};
        Doorbell<World> bell{one, 3, {0, 2}};
        SoundPace p;
        for (unsigned i = 0; i < 7000; ++i) one.pieces.push_back(one.us + 10000. * i + 137);
        if (line) { assert(one.wake.io.take(nullptr, nullptr)); bell.open(true); one.wake.begin(uint64_t(one.us / 1000)); }
        for (const double end = one.us + 10e6; one.us < end;) { one.us += 15; one.step(); const unsigned ms = p.rest(true, false, unsigned(one.us / 1000));
            if (line) one.wake.rest(uint64_t(one.us / 1000), one.wake.trust.relies() ? SoundPace::lineMs : ms, true, false, [&] { return bell.take(); });
            else { ++one.sleeps; one.pass(one.us + ms * 1125.); } }
        one.sleeps = 0;
        one.worst = 0;
        const unsigned done = one.done;
        for (const double end = one.us + 60e6; one.us < end;) { one.us += 15; one.step(); const unsigned ms = p.rest(true, false, unsigned(one.us / 1000));
            if (line) one.wake.rest(uint64_t(one.us / 1000), one.wake.trust.relies() ? SoundPace::lineMs : ms, true, false, [&] { return bell.take(); });
            else { ++one.sleeps; one.pass(one.us + ms * 1125.); } }
        assert(one.done - done >= 5999);
        printf("with sound, %s%s: %.1f sleeps a second, a piece waits %.2f ms at most\n", line ? "the line" : "looking", lose ? ", one ring of 30 lost" : "", one.sleeps / 60., one.worst / 1000);
        assert(line ? one.sleeps / 60. < 110 && one.worst < (lose ? 14000 : 100) : one.sleeps / 60. > 850 && one.worst < 1200);
        if (line) assert(bell.strange == 2 && bell.stranger == 19u << 16 && one.allowed == (std::set<uint32_t>{3u << 16, 3u << 16 | 2}));
        bell.open(false);
        if (line) assert(one.allowed.empty());
    }
    // A doorbell that falls silent: eight pieces are found by the looks, and then it is looked each millisecond again.
    {
        World one;
        w = &one;
        Doorbell<World> bell{one, 3, {0, 2}};
        for (unsigned i = 0; i < 3000; ++i) one.pieces.push_back(one.us + 10000. * i + 137);
        assert(one.wake.io.take(nullptr, nullptr));
        bell.open(true);
        one.wake.begin(uint64_t(one.us / 1000));
        for (const double end = one.us + 25e6; one.us < end;) {
            one.us += 15;
            one.step();
            if (one.us > end - 15e6) one.deaf = true;
            if (one.us > end - 5e6 && one.worst > 1300) { assert(one.wake.trust.phase == surface6::LineTrust::Over); one.worst = 0; }
            one.wake.rest(uint64_t(one.us / 1000), one.wake.trust.relies() ? SoundPace::lineMs : SoundPace::soundMs, true, false, [&] { return bell.take() || !one.waiting.empty(); });
        }
        assert(one.wake.trust.phase == surface6::LineTrust::Over && one.worst < 1300);
        // One that rings without end is not taken for a message.
        struct Mad { enum { Ipcc }; uint32_t get(int, uint32_t) { return 3u << 16; } void set(int, uint32_t, uint32_t) {} } mad;
        assert(!(Doorbell<Mad>{mad, 3, {0, 2}}.take()));
    }
    puts("PASS the audio processor's thread: a look every 100 ms without sound, and with the doorbell it sleeps between two pieces of it");
}
