// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/touch/TouchRest.h on a controller that sleeps and wakes as Microsoft's specification says, and on ones that do not: that take no word, do not come back by it, by the start anew or
// by their reset line, whose line stays low or asks for nothing. The start anew takes its time in this model too (i2c-hid.c: 60 ms, the reset, 60 ms, the description).
#undef NDEBUG
#include "../../drivers/touch/TouchRest.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
using Rest = surface6::TouchRest<struct Panel>;
static const char *scenario = "";
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s, line %d: %s\n", scenario, __LINE__, #x); exit(1); } } while (0)

struct Panel {
    Rest rest{*this};
    unsigned time = 1000;
    // The controller. WAKES: it asks by its line when a finger comes in its sleep. HEALS: what brings it back, 0 the word, 1 the start anew, 2 the reset line; DEAF: so many words it does not take.
    bool asleep = false, hangs = false, wakes = false, lineLow = false;
    bool mute = false, lies = false;            // it takes the word and does not come back; it says no to the word for sleep and sleeps all the same
    unsigned heals = 0, deaf = 0, refuses = 0, resets = 0, pulses = 0, sleeps = 0, ons = 0, brokenUntil = 0;
    // The driver: when the start anew is through, 0 not under way; what it has read.
    unsigned readyAt = 0, seen = 0, ups = 0, told = 0, touchedIn = 0;
    bool busError = false, other = false;
    unsigned slow = 0;
    bool running = true, failed = false, finger = false, queued = false, liftQueued = false, was = false;
    bool dark = false, wanted = false;

    unsigned ms() const { return time; }
    void pause(unsigned n) { CHECK(n && n <= 400); time += n; }
    bool rang() { const bool was = noted || line(); noted = false; return was; }
    bool noted = false;                         // the line was low for a moment
    unsigned onAt = 0, comes = 0;               // the last ON; how long it takes after one
    bool there() { time += 1; asked = true; if (deaf) { --deaf; return false; } return !hangs || mute; }
    bool asked = false;                         // and answered
    bool line() const { return lineLow || ((queued || liftQueued) && (!asleep || wakes)); }
    bool runs() const { return running; }
    bool dead() const { return failed; }
    bool idle() const { return running && !was && !line(); }
    unsigned reports() const { return seen; }
    unsigned lifts() const { return ups; }
    void tap() { ++told; }
    int power(bool on)
    {
        CHECK(running || !on || rest.state == Rest::Rests);
        time += 1;
        if (!on) { CHECK(wanted && dark); if (refuses) { --refuses; asleep |= lies; return 1; } ++sleeps; asleep = true; if (heals) hangs = true; return 0; }
        ++ons;
        CHECK(asked && (!hangs || mute));       // no word to one that is not there
        asked = false;
        if (hangs) return 0;
        asleep = false;
        onAt = time;
        return 0;
    }
    bool answers() { CHECK(asleep || hangs || time - onAt >= 60); time += 1; if (comes > 60) { comes -= 60; return false; } return !asleep && !hangs; }
    void again(bool pulse)
    {
        ++resets;
        pulses += pulse;
        if (pulse) time += 160;
        if (time >= brokenUntil && (heals < 2 || pulse)) hangs = false;
        running = false;
        failed = hangs;
        was = false;                            // the driver lifts what was down
        readyAt = time + 300;
    }
    void touch() { finger = true; queued = true; }
    void lift() { finger = false; liftQueued = true; }
    // One round of the driver's loop, and what the finger has done meanwhile.
    void step()
    {
        const unsigned at = time, ms = rest.turn(wanted, dark);
        if (ms) { CHECK(rest.state == Rest::Rests && asleep && ms <= 50); time += ms; return; }
        if (!running) {
            if (!failed && time >= readyAt) { if (hangs) failed = true; else { asleep = false; running = true; } }
            time += 20;
        } else {
            CHECK(!asleep && !hangs);           // never looked at while it sleeps
            if (busError) { busError = false; running = false; failed = true; time += 20; return; }
            if (slow) { --slow; time += 130; return; }                                     // a transfer that ran out of time
            if (other) { other = false; lineLow = false; time += 8; return; }              // a report that is no finger's
            if (queued) { queued = false; ++seen; was = true; }
            else if (liftQueued) { liftQueued = false; ++seen; if (was) ++ups; was = false; }
            else if (lineLow) time += 1;
            time += 8;
        }
        CHECK(time > at);
    }
    void run(unsigned for_) { const unsigned end = time + for_; while (int(end - time) > 0) step(); }
    void rests() { wanted = dark = true; run(3000); CHECK(rest.state == Rest::Rests && asleep); }
    bool good() const { return running && !asleep && rest.state == Rest::Awake; }
};

static unsigned cases = 0;
int main()
{
    scenario = "plain";
    {
        Panel p; p.run(100000); CHECK(!p.sleeps && !p.ons && !p.resets);
        p.dark = true; p.run(100000); CHECK(!p.sleeps && !p.ons);                                   // the switch is off: nothing is said to it
        p.wanted = true; p.run(1900); CHECK(!p.sleeps); p.run(300); CHECK(p.sleeps == 1 && p.asleep);
        p.run(3600000); CHECK(p.sleeps == 1 && !p.ons);
        p.dark = false; p.run(120); CHECK(p.good() && p.ons == 1 && p.rest.took >= 60 && p.rest.took <= 65 && !p.resets && p.rest.seconds >= 3600);
        p.touch(); p.run(50); p.lift(); p.run(50); CHECK(p.ups == 1 && !p.told);
        for (unsigned i = 0; i < 50; ++i) { p.dark = true; p.run(5000); CHECK(p.asleep); p.dark = false; p.run(1000); CHECK(p.good()); }
        CHECK(p.sleeps == 51 && !p.rest.failed);
        // Off again: it is started anew once, and then left alone.
        p.wanted = false; p.run(2000); CHECK(p.good() && p.resets == 1 && !p.pulses); p.dark = true; p.run(60000); CHECK(p.resets == 1 && p.sleeps == 51 && !p.rest.failed);
        ++cases;
    }
    scenario = "off while it rests";
    { Panel p; p.rests(); p.wanted = false; p.run(2000); CHECK(p.good() && p.resets == 1); ++cases; }
    scenario = "a finger that stays keeps it awake";
    { Panel p; p.touch(); p.run(50); p.wanted = p.dark = true; p.run(60000); CHECK(!p.sleeps); p.lift(); p.run(1900); CHECK(!p.sleeps); p.run(400); CHECK(p.asleep); ++cases; }
    scenario = "one that asks by its line";
    for (unsigned down = 0; down < 700; down += 3) {
        Panel p; p.wakes = true; p.rests(); p.touch();
        if (down < 50) { p.run(1); } else p.run(down);
        p.lift(); p.run(1000);
        // Lit by the finger's own end, or by a word for it, once.
        CHECK(p.good() && p.rest.alerts == 1 && p.ups + p.told == 1 && !p.rest.failed && p.rest.fingers == 1);
        p.run(3000); CHECK(p.asleep);
        ++cases;
    }
    // Only the end is left of a finger that was gone at once: the router counts nothing, so it is told.
    { Panel p; p.wakes = true; p.rests(); p.liftQueued = true; p.run(1000); CHECK(!p.ups && p.told == 1); ++cases; }
    { Panel p; p.wakes = true; p.rests(); p.slow = 4; p.liftQueued = true; p.run(1500); CHECK(!p.ups && p.told == 1); ++cases; }      // heard of after the 300 ms
    scenario = "asks with something that is no finger";
    { Panel p; p.rests(); p.lineLow = p.other = true; p.run(1500); CHECK(!p.rest.fingers && !p.told && p.rest.alerts == 1 && p.good()); ++cases; }
    scenario = "the bus fails after a rest";
    for (const bool dark : {false, true}) { Panel p; p.rests(); p.dark = false; p.run(1000); CHECK(p.good()); p.dark = dark; p.busError = true; p.run(1500); CHECK(p.good() && p.resets == 1 && p.rest.failed); ++cases; }
    scenario = "one that does not ask";
    { Panel p; p.rests(); p.touch(); p.run(200); p.lift(); p.run(5000); CHECK(p.asleep && !p.rest.alerts && !p.told); p.queued = p.liftQueued = false; p.dark = false; p.run(100); CHECK(p.good()); ++cases; }
    scenario = "a line that asks for nothing";
    { Panel p; p.rests(); for (unsigned i = 0; i < 40 && !p.rest.failed; ++i) { p.lineLow = true; p.run(60); p.lineLow = false; p.run(4000); } CHECK(p.rest.failed && p.rest.why == Rest::Restless && p.rest.alerts == 5 && p.good() && !p.told && !p.resets); ++cases; }
    { Panel p; p.rests(); p.lineLow = true; p.run(600000); CHECK(p.good() && p.sleeps == 1 && !p.told); ++cases; }
    scenario = "the word for sleep is refused";
    { Panel p; p.refuses = 2; p.wanted = p.dark = true; p.run(6000); p.rests(); CHECK(p.rest.times == 3 && !p.rest.failed); ++cases; }
    { Panel p; p.refuses = 100; p.wanted = p.dark = true; p.run(600000); CHECK(p.rest.failed && p.rest.why == Rest::Refused && p.refuses == 97 && p.good() && !p.resets); ++cases; }
    { Panel p; p.refuses = 2; p.lies = true; p.wanted = p.dark = true; p.run(6000); CHECK(!p.rest.failed && p.ons == 2); ++cases; }
    scenario = "takes the word and does not wake";
    { Panel p; p.mute = true; p.heals = 1; p.rests(); p.dark = false; p.run(2000); CHECK(p.good() && p.rest.failed && p.resets == 1); ++cases; }
    scenario = "slow to wake";
    for (unsigned deaf = 1; deaf <= 4; ++deaf) { Panel p; p.rests(); p.deaf = deaf; p.dark = false; p.run(1000); CHECK(p.good() && !p.rest.failed && !p.resets && p.rest.slowest >= 80 * deaf); ++cases; }
    for (const unsigned comes : {61u, 130u, 250u}) { Panel p; p.rests(); p.comes = comes; p.dark = false; p.run(1000); CHECK(p.good() && !p.rest.failed && !p.resets); ++cases; }
    scenario = "its line is low for a moment only";
    { Panel p; p.rests(); p.deaf = 3; p.noted = true; while (p.rest.state != Rest::Awake) p.step(); p.run(100); p.liftQueued = true; p.run(1000); CHECK(p.told == 1); ++cases; }     // it took long to wake, and then to say why
    { Panel p; p.rests(); p.run(500); p.noted = true; p.run(60); CHECK(p.rest.alerts == 1); p.run(1000); CHECK(p.good() && !p.told && !p.rest.failed); p.run(3000); CHECK(p.asleep && p.rest.alerts == 1); ++cases; }
    scenario = "does not wake by the word";
    for (unsigned heals = 1; heals <= 2; ++heals) {
        Panel p; p.heals = heals; p.rests(); p.dark = false; p.run(heals == 1 ? 1500 : 3500);
        CHECK(p.good() && p.rest.failed && p.rest.why == Rest::Silent && p.pulses == (heals == 2));
        p.touch(); p.run(50); p.lift(); p.run(50); CHECK(p.ups == 1);
        p.dark = true; p.run(600000); CHECK(p.sleeps == 1 && p.good());                           // no more of it in this start
        ++cases;
    }
    scenario = "gone for a long time";
    for (unsigned gone : {5000u, 60000u, 3600000u}) {
        Panel p; p.heals = 1; p.rests(); p.brokenUntil = p.time + gone; p.dark = false; p.run(gone + 13000);
        CHECK(p.good() && p.rest.failed); CHECK(p.resets < 10 + gone / 8000);
        ++cases;
    }
    scenario = "lit at any moment";
    for (unsigned at = 1; at < 2400; at += 7) { Panel p; p.wanted = p.dark = true; p.run(at); p.dark = false; p.run(180); CHECK(p.good() && !p.resets); ++cases; }
    scenario = "what is known of it";
    {
        using T = surface6::TouchTrust;
        CHECK(T::of("rings   ") == T::Rings && T::of("fails   ") == T::Fails && T::of("rings") == T::Rings && !T::of("ring    ") && !T::of("ringsx  ") && !T::of("") && !T::of("unknown "));
        CHECK(!T::wants(0, T::Rings) && T::wants(1, T::Unknown) && T::wants(1, T::Fails) && !T::wants(2, T::Unknown) && !T::wants(2, T::Fails) && T::wants(2, T::Rings));
        CHECK(!T::learns(0, 2, false) && T::learns(0, 3, false) == T::Rings && T::learns(T::Rings, 0, false) == T::Rings && T::learns(T::Rings, 9, true) == T::Fails && T::learns(T::Fails, 3, false) == T::Rings);
        ++cases;
    }
    printf("touch rest: %u cases\n", cases);
}
