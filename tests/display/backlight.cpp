// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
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
    {   // The scale: 600 nits at the top, 300 far above the middle, 2 at the bottom, and never out by asking for no light.
        auto *b = fresh();
        b->requestNits(nits(600), X1EBacklight::kSourceSwap); pass(50);
        b->requestNits(nits(300), X1EBacklight::kSourceSwap); pass(50);
        b->requestNits(nits(1), X1EBacklight::kSourceSwap); pass(50);
        b->requestNits(nits(900), X1EBacklight::kSourceSwap); pass(50);
        b->requestNits(0, X1EBacklight::kSourceNits); pass(50);
        assert((levels == V{4095, 2868, 53, 4095, 20}));
        // The system keeps its hands off the top of the slider: four bytes, all zero.
        assert((IOService::bytes["energy-saving"] == std::vector<uint8_t>{0, 0, 0, 0}));
    }
    {   // The slider's own steps, as the system reads them: 17 numbers of 16.16 nits, and a byte that is not zero to have them used.
        const auto &raw = IOService::bytes["backlight-marketing-table"], &use = IOService::bytes["backlight-marketing-table-force"];
        assert(raw.size() == 68 && use.size() == 4 && use[0] == 1);
        double step[17];
        for (unsigned i = 0; i < 17; ++i) step[i] = (raw[4 * i] | raw[4 * i + 1] << 8 | raw[4 * i + 2] << 16 | uint32_t(raw[4 * i + 3]) << 24) / 65536.;
        assert(step[0] == 2 && step[8] == 140 && step[16] == 600);              // the least, the middle and the most of the service
        for (unsigned i = 1; i < 16; ++i) {
            assert(step[i + 1] - step[i] > step[i] - step[i - 1]);              // no step is smaller than the one before,
            assert(step[i + 1] / step[i] <= step[i] / step[i - 1]);             // and none looks larger
        }
        // Each is a level of its own on the panel.
        unsigned before = 0;
        for (const double n : step) {
            const unsigned level = x1e_bl::nitsQ16ToLevel(uint64_t(n * 65536), 600, 20, 4095);
            assert(level >= before + 30);
            before = level;
        }
    }
    {   // The light at a level, as it was measured (level, share of the light at the highest one): within a fifth, and 9 % on average.
        struct { unsigned level; double share; } seen[] = {{97, .0066}, {179, .0117}, {305, .0175}, {561, .0339}, {956, .0717}, {991, .0813}, {1278, .1201},
            {1479, .1663}, {1710, .2193}, {1978, .2828}, {2288, .3602}, {2425, .3939}, {2646, .3929}, {2888, .4986}, {3061, .5861}, {3439, .6760}, {3540, .8122}};
        double off = 0;
        for (const auto &s : seen) {
            const double ratio = surface6::PanelLight::share(s.level, 4095) / 65536. / s.share;
            assert(ratio > .8 && ratio < 1.2);
            off += (ratio - 1) * (ratio - 1);
        }
        assert(off / 17 < .1 * .1);
        // There and back it is the same level, the light only grows, and the ends are the ends. Also for a panel with 2047 levels.
        for (const unsigned most : {4095u, 2047u}) {
            for (unsigned level = 0; level <= most; ++level) {
                assert(surface6::PanelLight::level(surface6::PanelLight::share(level, most), most) == level);
                assert(!level || surface6::PanelLight::share(level, most) > surface6::PanelLight::share(level - 1, most));
                const uint64_t q = x1e_bl::levelToNitsQ16(level, 600, most);
                assert(!level || x1e_bl::nitsQ16ToLevel(q, 600, 1, most) == level);
            }
            assert(!surface6::PanelLight::share(0, most) && surface6::PanelLight::share(most, most) == 65536 && surface6::PanelLight::share(9999, most) == 65536);
        }
        assert(!surface6::PanelLight::share(5, 0) && surface6::PanelLight::level(70000, 4095) == 4095);
        // What the system reads at the start, for the level of the firmware: 67 nits.
        assert(x1e_bl::levelToNitsQ16(1188, 600, 4095) >> 16 == 67);
    }
    {   // Out, what is asked meanwhile, and on again.
        auto *b = fresh();
        b->requestNits(nits(300), X1EBacklight::kSourceSwap); pass(50);
        b->power(false); b->power(false); pass(1000);
        assert((levels == V{2868, 0}));
        b->requestNits(0, X1EBacklight::kSourceSwap);
        b->requestNits(nits(150), X1EBacklight::kSourceSwap); pass(1000);
        assert(panel == 0 && levels.size() == 2);
        b->power(true); pass(50);
        assert((levels == V{2868, 0, 1952}));
        b->requestNits(nits(150), X1EBacklight::kSourceSwap); pass(50);
        assert(levels.size() == 3);         // it is there already
        b->power(false); pass(50); b->power(true); pass(50);
        assert(panel == 1952);
    }
    {   // A change that was still on its way when the display went out is what it comes back with; off and on at once ends lit.
        auto *b = fresh();
        b->requestNits(nits(300), X1EBacklight::kSourceSwap); pass(1);
        b->requestNits(nits(150), X1EBacklight::kSourceSwap);
        b->power(false); pass(100);
        assert(panel == 0 && levels.back() == 0);
        b->power(true); pass(100);
        assert(panel == 1952);
        b->power(false); b->power(true); pass(100);
        assert(panel == 1952);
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
        assert(panel == 2868);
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
        assert(panel == 2868);
    }
    puts("PASS the backlight: 600 nits by the measured light, out and on, what is asked in the dark, and it comes back however long the panel refuses");
}
