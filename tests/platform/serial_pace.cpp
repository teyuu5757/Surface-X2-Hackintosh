// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// platform/sam/SerialPace.h under the real protocol (Sam.h) and the real sleep (LineWake.h): how often the SAM's thread goes to sleep for one minute of the battery's rounds, with each level of
// the switch, that no answer is lost and none comes later, and what happens with an interrupt that is refused, never comes, never ends, or gets lost.
#include "../../drivers/battery/Charge.h"
#include "../../platform/LineWake.h"
#include "../../platform/sam/Sam.h"
#include "../../platform/sam/SerialPace.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <deque>
#include <vector>
using namespace sam;

static struct World *w;
struct Io {
    static constexpr unsigned id = 0;
    bool take(void (*)(void *), void *);
    void arm(unsigned ms);
    void cancel();
    bool block();
    void wake();
    void let(bool on);
};
struct Clock { static void nap(unsigned); static void doze(); static void spin(unsigned); static uint64_t ms(); };
using Pace = SerialPace<surface6::LineWake<Io>, Clock>;

struct World {
    enum Kind { Good, None, Deaf, Storm, Loses } kind = Good;
    // In us. A byte takes 2.5 at 4 Mbaud; the SAM confirms at once and has the answer a little later. NAP: what a sleep of a few us really takes here.
    static constexpr unsigned confirm = 60, answer = 650, nap = 20, room = 64;
    struct Byte { double at; uint8_t value; };
    std::deque<Byte> air;               // on its way to us
    struct Frame { double at; std::vector<uint8_t> bytes; };
    std::deque<Frame> later;            // what will come by itself, one after the other, and not in the middle of an answer
    std::deque<uint8_t> fifo;
    double us = 1000000;
    unsigned sleeps = 0, lost = 0, rings = 0, enabled = 0, full = 0;
    double spun = 0, due = 0, lastWord = 0;
    bool armed = false, woken = false, open = false, latched = false, ac = true, silent = false;
    void (*handler)(void *) = nullptr;
    void *context = nullptr;
    Pace pace{};

    void irq()
    {
        if (!open || !enabled || !handler || kind == Deaf || !(latched || kind == Storm)) return;
        ++rings;
        handler(context);
        assert(!open);
    }
    // The time goes on until TO, or until somebody wakes the thread.
    void pass(double to)
    {
        while (!woken) {
            if (!later.empty() && air.empty() && later.front().at <= to) { say(later.front().at > us ? later.front().at : us, later.front().bytes); later.pop_front(); }
            // The last word's interrupt comes 40 us behind it.
            const bool tail = lastWord && lastWord + 40 <= to && (air.empty() || lastWord + 40 <= air.front().at);
            if (tail) { us = us < lastWord + 40 ? lastWord + 40 : us; lastWord = 0; if (!fifo.empty()) latch(); continue; }
            if (air.empty() || air.front().at > to) break;
            us = us < air.front().at ? air.front().at : us;
            if (fifo.size() == room) ++full; else fifo.push_back(air.front().value);
            lastWord = air.front().at;
            air.pop_front();
            if (fifo.size() == 8) latch();
        }
        if (!woken && us < to) us = to;
    }
    void latch() { if (kind == Loses && !(++lost % 20)) return; latched = true; irq(); }
    void say(double at, const std::vector<uint8_t> &bytes) { for (uint8_t b : bytes) air.push_back({at += 2.5, b}); }
};

bool Io::take(void (*f)(void *), void *c) { assert(!w->handler); w->handler = f; w->context = c; w->open = w->kind != World::None; return w->kind != World::None; }
void Io::arm(unsigned ms) { assert(!w->armed && ms); w->armed = true; w->woken = false; w->due = w->us + ms * 1000 + (ms * 125 < 1000 ? ms * 125 : 1000); }
void Io::cancel() { assert(w->armed); w->armed = false; }
bool Io::block() { assert(w->armed); ++w->sleeps; w->pass(w->due); w->armed = false; const bool out = !w->woken; w->woken = false; w->us += 5; return out; }
void Io::wake() { if (w->armed) w->woken = true; }
void Io::let(bool on) { w->open = on; if (on) w->irq(); }
void Clock::nap(unsigned us) { ++w->sleeps; w->pass(w->us + World::nap + us); }
void Clock::doze() { ++w->sleeps; w->pass(w->us + 1145); }
void Clock::spin(unsigned us) { w->spun += us; w->pass(w->us + us); }
uint64_t Clock::ms() { return uint64_t(w->us / 1000); }

// What Uart.h is to the protocol.
struct Port {
    bool there() { w->pass(w->us); return !w->fifo.empty(); }
    uint64_t us() { return uint64_t(w->us); }
    void interrupts(bool on) { w->enabled = on; }
    void wait(uint64_t elapsed) { w->pace.wait(elapsed); }
    int read(uint8_t &b)
    {
        w->latched = false;
        if (!there()) return 0;
        b = w->fifo.front();
        w->fifo.pop_front();
        return 1;
    }
    bool send(const uint8_t *p, unsigned n)
    {
        for (const double end = w->us + n * 2.5; w->us < end;) w->pace.brief(1);
        if (n == 10 || w->silent) return true;
        uint8_t ack[10];
        seal(ack, 0x40, p[5], 0);
        w->say(w->us + World::confirm, {ack, ack + 10});
        unsigned size = 0;
        for (const auto &c : commands) if (c.category == p[9] && c.id == p[15]) size = c.size;
        std::vector<uint8_t> f(18 + size);
        memcpy(f.data() + 8, p + 8, 8);
        f[10] = 0; f[11] = 1;
        auto put = [&](unsigned at, uint32_t v) { for (unsigned i = 0; i < 4; ++i) f[16 + at + i] = uint8_t(v >> 8 * i); };
        if (p[9] == 2 && p[15] == 1) put(0, 0x1f);
        if (p[9] == 2 && p[15] == 2) { put(5, 55000); put(9, 50000); put(17, 12000); }
        if (p[9] == 2 && p[15] == 3) { put(0, 0); put(8, 40000); put(12, 12000); }
        if (p[9] == 2 && p[15] == 13) put(0, w->ac);
        if (p[9] == 3 && p[15] == 4) { f[16] = 0xff; f[17] = 0; }
        if (p[9] == 3 && p[15] == 1) { f[16] = 3000 & 255; f[17] = 3000 >> 8; }
        seal(f.data(), 0x80, 0x61, size + 8);
        w->say(w->us + World::answer, f);
        return true;
    }
};
static void rang(void *c) { static_cast<Pace *>(c)->wake.ring(); }

// SurfaceSAM::sleep() and rest() without a cover, and the questions of run().
struct Driver {
    Port port{};
    Link<Port> link{port};
    Pack pack{};
    Thermal thermal{};
    Fan fan{};
    unsigned rounds = 0, bad = 0;
    bool cover = false;                     // one is there, which speaks when it wants to
    void sleep(unsigned left)
    {
        w->pace.turn(port, rang, &w->pace);
        const unsigned step = cover ? Pace::coverMs : 250, ms = left < step ? left : step;
        if (w->pace.listens()) w->pace.sleep(left < 250 ? left : 250, cover, [this] { return port.there(); });
        else { ++w->sleeps; w->pass(w->us + ms * 1000 + 1000); }
    }
    bool rest(unsigned ms)
    {
        const double from = w->us;
        for (;;) {
            (void)link.listen();
            const unsigned gone = unsigned((w->us - from) / 1000);
            if (gone >= ms) return false;
            sleep(ms - gone);
        }
    }
    void minute()
    {
        for (const double end = w->us + 60e6; w->us < end; ++rounds) {
            Sample v{};
            bad += sample(link, pack, v, rounds % 20 == 0) != Ok;
            (void)fan.read(link);
            bad += fan.error;
            if (thermal.cursor || rounds % 10 == 0) thermal.poll(link, [&](unsigned, unsigned, int, unsigned e) { bad += e; });
            (void)charge::watch(3000, v.external, [&](unsigned n) { return rest(n); }, [&](bool &on) { const bool no = adapter(link, on); bad += no; return !no; });
        }
    }
};
// Keys, a hundred milliseconds apart or so: reports that come by themselves, each with the time at which it was whole.
struct Keys { std::deque<double> when; unsigned heard = 0; double worst = 0; } keys;
static void event(void *, const Event &e)
{
    if (e.category != 0x15) return;
    assert(!keys.when.empty());
    ++keys.heard;
    if (w->us - keys.when.front() > keys.worst) keys.worst = w->us - keys.when.front();
    keys.when.pop_front();
}
static void type(unsigned n)
{
    double at = w->us + 5000;
    for (unsigned i = 0; i < n; ++i, at += 20000 + rand() % 160000) {
        uint8_t f[18 + 9] = {0xaa, 0x55, 0, 0, 0, 0, 0, 0, 0x80, 0x15, 0, 2, 1, 0x15, 0, 0};
        seal(f, 0, uint8_t(i), 17);
        w->later.push_back({at, {f, f + sizeof(f)}});
        keys.when.push_back(at + 2.5 * sizeof(f));
    }
}

int main()
{
    unsigned sleeps[3];
    double spun[3];
    for (unsigned level = 0; level < 3; ++level) {
        World one;
        w = &one;
        one.pace.level = level;
        Driver d;
        d.link.heard = event;
        d.minute();
        one.sleeps = 0;
        one.spun = 0;
        const unsigned asked = d.link.counts.tx;
        d.minute();
        assert(!d.bad && !d.link.counts.timeout && !d.link.counts.retries && !one.full);
        sleeps[level] = one.sleeps;
        spun[level] = one.spun;
        assert(one.pace.line == (level == 2 ? unsigned(Pace::On) : unsigned(Pace::Untried)) && one.enabled == (level == 2));
        printf("level %u: %u questions a minute, %u sleeps (%.1f a second), %.2f ms a second on the clock\n", level, d.link.counts.tx - asked, one.sleeps, one.sleeps / 60., one.spun / 60000);
    }
    assert(sleeps[1] * 10 < sleeps[0] && sleeps[2] <= sleeps[1] && spun[1] < 60 * 5000);

    // With a cover: every key arrives, with the line at once and without the looks every 4 ms.
    for (unsigned level = 0; level < 3; ++level) {
        World one;
        w = &one;
        one.pace.level = level;
        Driver d;
        d.link.heard = event;
        d.cover = true;
        keys = {};
        d.sleep(1);
        type(600);
        d.minute();
        one.sleeps = 0;
        keys = {};
        one.later.clear();
        type(550);
        d.minute();
        assert(keys.heard == 550 && !d.bad && !one.full && (level < 2 ? keys.worst < 6500 : one.pace.relies() && keys.worst < 2500));
        printf("with a cover, level %u: %.1f sleeps a second, a key waits %.2f ms at most\n", level, one.sleeps / 60., keys.worst / 1000);
    }

    // A charger is seen as soon as before: within half a second, whatever the level.
    for (unsigned level = 0; level < 3; ++level) {
        World one;
        w = &one;
        one.pace.level = level;
        Driver d;
        d.link.heard = event;
        d.minute();
        one.ac = false;
        const double from = one.us;
        bool on = true;
        (void)charge::watch(3000, true, [&](unsigned n) { return d.rest(n); }, [&](bool &is) { const bool ok = adapter(d.link, is) == Ok; on = is; return ok; });
        assert(!on && one.us - from < 510000);
    }
    // No line, one that is never heard, one that does not stop, and one that loses every twentieth ring: all keys and answers come. A lost one waits for the next look, a twentieth of a second.
    for (auto kind : {World::None, World::Deaf, World::Storm, World::Loses}) {
        World one;
        w = &one;
        one.kind = kind;
        one.pace.level = Pace::Line;
        Driver d;
        d.link.heard = event;
        d.cover = true;
        keys = {};
        d.sleep(1);
        type(6000);
        for (unsigned i = 0; i < 12; ++i) d.minute();
        assert(!d.bad && !d.link.counts.timeout && !one.full && keys.heard == 6000);
        assert(keys.worst < (kind == World::Loses ? 52000 : 6500));
        if (kind == World::None) assert(one.pace.line == Pace::Refused && !one.pace.listens() && !one.enabled);
        if (kind == World::Deaf || kind == World::Storm) assert(!one.pace.relies());
        if (kind == World::Storm) assert(!one.open);
        // Back to the clock, and the engine does not ask any more.
        one.pace.level = Pace::Awake;
        d.minute();
        assert(one.pace.line == Pace::Untried && !one.enabled && !one.open && !d.bad);
    }
    // And on again: the line is taken once in a start.
    {
        World one;
        w = &one;
        Driver d;
        d.link.heard = event;
        for (unsigned i = 0; i < 3; ++i) { one.pace.level = Pace::Line; d.minute(); assert(one.pace.listens()); one.pace.level = Pace::Naps; d.minute(); assert(!one.enabled && !one.open); }
        one.pace.level = Pace::Line;
        d.minute();
        one.pace.stop(d.port);
        assert(!one.enabled && !one.open && one.pace.line == Pace::Untried);
    }
    // A line that is relied on and falls silent for good: the keys that come are found by the looks, and after eight of them it is looked for every 4 ms again. Switched off in the middle, too.
    for (bool off : {false, true}) {
        World one;
        w = &one;
        one.pace.level = Pace::Line;
        Driver d;
        d.link.heard = event;
        d.cover = true;
        keys = {};
        d.sleep(1);
        type(600);
        d.minute();
        assert(one.pace.relies());
        if (off) one.pace.level = Pace::Awake; else one.kind = World::Deaf;
        one.later.clear();
        keys = {};
        type(500);
        d.minute();
        d.minute();
        assert(keys.heard == 500 && keys.worst < 52000);
        keys.worst = 0;
        assert(!one.pace.relies() && !d.bad && !one.full);
        type(500);
        d.minute();
        d.minute();
        assert(keys.heard == 1000 && keys.worst < 6500);
    }
    // A SAM that says nothing: each question ends after its 75 ms, with every level, and the clock does not run for all of them.
    for (unsigned level = 0; level < 3; ++level) {
        World one;
        w = &one;
        one.silent = true;
        one.pace.level = level;
        Driver d;
        d.sleep(1);
        const double from = one.us;
        bool on;
        assert(adapter(d.link, on) == NoReply && one.us - from < 3 * 80000 && one.spun < 12000);
    }
    puts("PASS the SAM's serial engine: as many answers, as soon, for a tenth of the sleeps, and every kind of bad interrupt");
}
