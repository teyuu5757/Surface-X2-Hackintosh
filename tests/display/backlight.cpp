// SPDX-License-Identifier: MIT
// drivers/display/X1EBacklight.h as it is, on a kernel made of a clock and one timer (test_backlight.py has its headers): the levels that reach
// the panel when the system puts it out and on, asks for a brightness meanwhile, and when the panel does not answer.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>
#include "../../drivers/display/X1EBacklight.h"

static std::vector<unsigned> levels;        // what the panel took
static unsigned panel = 1188, tried, refuse;
static bool quiet;                          // the level arrives, but the panel's answer does not
int x1eEdpSetRaw(uint16_t raw, bool)
{
    ++tried;
    if (refuse) { --refuse; return -1; }
    panel = raw;
    levels.push_back(raw);
    return quiet ? -1 : 0;
}
void x1eEdpEnsureInited(uint16_t *now, uint16_t *most) { *now = uint16_t(panel); *most = 4095; }

static void pass(unsigned ms)               // the timer runs whenever it is due
{
    const uint64_t end = kernelNow + ms * 1000000ull;
    while (IOTimerEventSource::one && IOTimerEventSource::one->due && IOTimerEventSource::one->due <= end) {
        auto *t = IOTimerEventSource::one;
        if (t->due > kernelNow) kernelNow = t->due;
        t->due = 0;
        t->fire();
    }
    kernelNow = end;
}
static uint64_t nits(unsigned n) { return uint64_t(n) << 16; }
static X1EBacklight *fresh()
{
    levels.clear(); panel = 1188; tried = refuse = 0; quiet = false;
    IOTimerEventSource::one = nullptr;
    kernelNow = 1000000000;
    static IOService display;
    auto *b = X1EBacklight::create(&display);
    assert(b && levels.empty());            // nothing is written before anybody asks
    return b;
}
using V = std::vector<unsigned>;

int main()
{
    {   // The scale: 600 nits at the top, 5 at the bottom, and never out by asking for no light.
        auto *b = fresh();
        b->requestNits(nits(600), X1EBacklight::kSourceSwap); pass(50);
        b->requestNits(nits(300), X1EBacklight::kSourceSwap); pass(50);
        b->requestNits(nits(1), X1EBacklight::kSourceSwap); pass(50);
        b->requestNits(nits(900), X1EBacklight::kSourceSwap); pass(50);
        b->requestNits(0, X1EBacklight::kSourceNits); pass(50);
        assert((levels == V{4095, 2048, 34, 4095, 20}));
    }
    {   // Out, what is asked meanwhile, and on again.
        auto *b = fresh();
        b->requestNits(nits(300), X1EBacklight::kSourceSwap); pass(50);
        b->power(false); b->power(false); pass(1000);
        assert((levels == V{2048, 0}));
        b->requestNits(0, X1EBacklight::kSourceSwap);
        b->requestNits(nits(150), X1EBacklight::kSourceSwap); pass(1000);
        assert(panel == 0 && levels.size() == 2);
        b->power(true); pass(50);
        assert((levels == V{2048, 0, 1024}));
        b->requestNits(nits(150), X1EBacklight::kSourceSwap); pass(50);
        assert(levels.size() == 3);         // it is there already
        b->power(false); pass(50); b->power(true); pass(50);
        assert(panel == 1024);
    }
    {   // A change that was still on its way when the display went out is what it comes back with; off and on at once ends lit.
        auto *b = fresh();
        b->requestNits(nits(300), X1EBacklight::kSourceSwap); pass(1);
        b->requestNits(nits(150), X1EBacklight::kSourceSwap);
        b->power(false); pass(100);
        assert(panel == 0 && levels.back() == 0);
        b->power(true); pass(100);
        assert(panel == 1024);
        b->power(false); b->power(true); pass(100);
        assert(panel == 1024);
    }
    {   // Lighting it again fails for half a minute: it is tried until it works, and not more often than five times in a second.
        auto *b = fresh();
        b->power(false); pass(50);
        assert(panel == 0);
        const unsigned before = tried;
        refuse = 150;
        b->power(true); pass(29000);
        assert(panel == 0 && tried - before >= 140 && tried - before <= 150);
        pass(2000);
        assert(panel == 1188 && !refuse);
        const unsigned after = tried;
        pass(10000);
        assert(tried == after);
    }
    {   // The same with a brightness from the system in between, which takes the place of the level that did not arrive.
        auto *b = fresh();
        b->power(false); pass(50);
        refuse = 40;
        b->power(true); pass(1000);
        b->requestNits(nits(300), X1EBacklight::kSourceSwap); pass(20000);
        assert(panel == 2048);
    }
    {   // The panel went out, but its answer was lost: it counts as out all the same.
        auto *b = fresh();
        quiet = true; b->power(false); pass(50);
        assert(panel == 0);
        pass(2000);
        quiet = false; refuse = 60;
        b->power(true); pass(20000);
        assert(panel == 1188);
    }
    {   // An ordinary level that does not arrive is given up after three more tries; the next request is a new one.
        auto *b = fresh();
        refuse = 100;
        b->requestNits(nits(300), X1EBacklight::kSourceSwap); pass(5000);
        assert(tried == 4 && panel == 1188);
        refuse = 0;
        b->requestNits(nits(300), X1EBacklight::kSourceSwap); pass(50);
        assert(panel == 2048);
    }
    puts("PASS the backlight: 600 nits, out and on, what is asked in the dark, and it comes back however long the panel refuses");
}
