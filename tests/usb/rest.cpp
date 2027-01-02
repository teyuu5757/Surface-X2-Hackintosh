// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// One worker for two controllers. The plugs, service threads, router and
// power management go on during pause() and disk writes, and macOS sets up what is plugged in.
// Times in simulated ms. review() has what was found in the first version, by name; it is run with the rest.
#include "../../drivers/usb/UsbRest.h"
#include "../../drivers/usb/UsbSupply.h"
#include "../../drivers/usb/UsbWishes.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

using Rule = surface6::UsbRule;
using Why = surface6::UsbWhy;
using Plug = surface6::UsbPlug;
static unsigned cases;
static const char *scenario = "default";
// On the way to 2 macOS's driver leaves the controller running, and on the way to 3 it does not start it (read in macOS 27.3's). Until 27.3-1.1.9 this model let it do both.
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s, case %u, line %d: %s\n", scenario, cases + 1, __LINE__, #x); exit(1); } } while (0)

struct Machine;
struct Port {
    using Rest = surface6::UsbRest<Port>;
    Machine &m;
    Rest rest{*this};
    Rule rule;
    explicit Port(Machine &machine) : m(machine) {}

    unsigned cap = 0x30, ip = 0x33310023, ports = 2, portsc[8]{};
    static constexpr unsigned original[] = {0x10001001, 0x840012, 0x411004};
    unsigned regs[3] = {original[0], original[1], original[2]};
    bool power = true, run = true, halted = false, hush = false, reserved = false;
    unsigned pm = 3, downDelay = 24, haltDelay = 16, upDelay = 12;
    unsigned suspendAt = 0, haltAt = 0, eventAt = 0;
    // The kernel's part: the highest of its two wishes counts. ALONE: only the first one is told, as until 27.3-1.1.8.
    unsigned wishes[2] = {3, 3}, seenWishes = 0;
    bool alone = false;
    unsigned top() const { return wishes[0] > wishes[1] ? wishes[0] : wishes[1]; }
    void saw() { seenWishes = wishes[0] << 4 | wishes[1]; }
    void settle();
    int wish(unsigned to);
    // macOS's setPowerFloor(): a lock. Who calls it with a state has it until he calls it with 0, everybody else stands until then. macOS has it while it sets up a device (SETUP ms), which
    // is what MADE says; it does not let go sooner because the device has been pulled out. OLD: our thread calls it, as until 27.3-1.1.22.
    enum Who { Nobody, Ours, Macos };
    Who has = Nobody;
    bool floor(Who who, unsigned to) { if (has != Nobody && has != who) return false; has = to ? who : Nobody; wishes[0] = to; settle(); return true; }
    bool old = false, made = false, pulled = false;
    unsigned setUp = 40, madeAt = 0;
    unsigned lowers = 0, raises = 0, delivered = 0, writes = 0, reads = 0, why = 0;
    unsigned drop = 0, step = 0, takes = 0, timeouts = 0;
    bool never = false, turns = false;
    unsigned dirtySince = 0;                 // it runs with a PHY that still sleeps
    // Last reference to an inactive driver. A sysctl reader can be preempted
    // after loading the pointer and before calling getPowerState().
    bool inactive = false, retained = false;
    bool open()
    {
        if (inactive) retained = false;
        else if (pm) retained = true;
        return retained && pm;
    }
    bool disk = true;
    const char *note = "";
    bool put(const char *word) { if (disk) note = word; return disk; }
    unsigned succeeds = 1;                   // 0 never, 3 on the third request
    bool connected = false, known = true, reported = false, taken = false, owner = false;
    unsigned changedAt = 0, waitingSince = 0, takeBy = 0;
    unsigned actionAt = 0;
    void (*action)(Port &) = nullptr;
    void (*atMark)(Port &) = nullptr;

    bool powered() const { return power; }
    unsigned state() const { return pm; }
    // What it has been told last. ATHOLD: what comes at the very last moment before nothing can come any more.
    unsigned told = 0;
    unsigned going() const { return told ? told : pm; }
    bool held = false;
    void (*atHold)(Port &) = nullptr;
    void hold(bool on) { CHECK(held != on); if (on && atHold) { auto f = atHold; atHold = nullptr; f(*this); } held = on; }
    bool runs() const { return run && !halted; }
    bool whole() const { return !memcmp(regs, original, sizeof(regs)); }
    void powers() const;                        // nobody reads it while its supply is low
    unsigned get(unsigned at)
    {
        powers();
        ++reads;
        if (at == 0) return cap;
        if (at == 4) return ports << 24;
        if (at == cap) return run | 0x40c;
        if (at == cap + 4) return halted;
        if (at == 0xc120) return ip;
        if (at == 0xc110) return regs[0];
        if (at == 0xc200) return regs[1];
        if (at == 0xc2c0) return regs[2];
        const unsigned offset = at - cap - 0x400;
        CHECK(!(offset % 16) && offset / 16 < ports && offset / 16 < 8);
        return portsc[offset / 16];
    }
    void set(unsigned at, unsigned value)
    {
        if (at == cap) {
            // The run bit alone, never an order, and given only to a controller that has halted. Nobody else has it, and macOS's driver is at 2, or has just left it.
            CHECK((value & ~1u) == 0x40c && reserved && !owner && pm >= 2 && held && going() >= 2);
            if (value & 1) { CHECK(halted && !run); run = true; halted = false; haltAt = 0; ++starts; }
            else { CHECK(pm == 2 && going() == 2 && runs() && !connected); run = false; ++stops; if (!turns) haltAt = nowAt() + haltDelay; }
            return;
        }
        // Told to sleep only while it stands; told to wake also if macOS's driver was the first.
        CHECK(rest.slept && reserved && !owner && (rule.rests || rule.dead || (pm == 2 && !run && halted)));
        CHECK(at == 0xc110 || at == 0xc200 || at == 0xc2c0);
        if (++writes != drop) regs[at == 0xc110 ? 0 : at == 0xc200 ? 1 : 2] = value;
    }
    unsigned starts = 0, stops = 0, lookAt = 0;
    unsigned nowAt() const;
    void pause(unsigned ms);
    bool mark(unsigned to);
    int floor(unsigned to);
    void tick(unsigned now);
    void plug(bool in);
    void take();
    void leave() { CHECK(owner); taken = owner = false; }
    void raise();
    bool on() const { return pm == 3 && runs(); }
    bool calm() const { return !run && halted && pm <= 2; }
    void sleep() { pm = 1; run = false; halted = true; suspendAt = haltAt = eventAt = 0; }
    void wakes(unsigned to) { pm = to; run = true; halted = false; }        // macOS's driver starts it on the way from 1 to 2
    void after(unsigned ms, void (*f)(Port &));
    unsigned plugWord() const { return (known ? 1u : 0u) | (reported ? 2u : 0u) | (taken ? 4u : 0u); }
};

// UsbRestDriver.h. RESERVED is this port's bit in usbRests, set before the
// second look at usbTaken. HUSH is controller.resting.
struct Supply {
    Machine &m;
    surface6::UsbSupply<Supply> step{*this};
    explicit Supply(Machine &machine) : m(machine) {}
    bool nominal = true, held = false;          // what the power processor has; the system sleeps or ends
    unsigned silent = 0, never = 0, votes = 0, lows = 0;
    bool mute = false;                          // the next way down is taken, but not answered
    bool disk = true, crystal = true;           // CRYSTAL: where both main clocks come from
    const char *note = "";
    bool slow() const { return crystal; }
    unsigned low(bool down);
    bool mark(unsigned to);
    void pause(unsigned ms);
};
struct Machine {
    Port a{*this}, b{*this};
    Supply supply{*this};
    bool second = false, calmA = false, calmB = false;      // SECOND: the switch is at 2
    unsigned time = 60000, stamp = time;
    bool wanted = false, publishing = true;
    bool paced = false;                         // as the driver's threads, each at its own pace (UsbRule::pace)
    unsigned looks = 0;
    Machine() { b.known = false; }
    void advance(unsigned ms)
    {
        for (; ms; --ms) {
            ++time;
            a.tick(time);
            b.tick(time);
            // What all of this is for: nobody needs it while it is low.
            CHECK(supply.nominal || (a.calm() && b.calm() && !a.owner && !b.owner));
            if (publishing && time % 50 == 0) stamp = time;
        }
    }
    void poll(Port &p)
    {
        if (!p.open()) return;
        Rule &r = p.rule;
        const unsigned seen = supply.step.low ? p.state() : p.rest.level();
        switch (r.next(p.plugWord(), stamp, seen, time)) {
        case Rule::Down:
            p.reserved = true;
            p.why = !wanted || !Plug::empty(p.plugWord()) ? unsigned(Why::Busy) : p.rest.look();
            if (p.why) { r.later(time); p.reserved = false; break; }
            p.why = p.rest.down();
            r.went(p.why, !p.rest.rests, time);
            if (!p.why) p.hush = true;
            else if (!p.rest.rests) p.reserved = false;
            break;
        case Rule::Up: {
            (&p == &a ? calmA : calmB) = false;
            if (!supply.step.up(time)) break;
            CHECK(supply.nominal);
            const unsigned from = time;
            p.why = p.rest.up();
            r.came(p.why, from, time);
            if (!p.why) p.reserved = false;
            break;
        }
        case Rule::Nothing: break;
        }
        (&p == &a ? calmA : calmB) = r.rests && r.proven && !r.dead && seen == 2;
        CHECK(p.reserved == p.rest.rests);
        CHECK(p.rest.rests || p.wishes[1] == 3);          // whatever macOS does with the other one
        CHECK(!p.hush || (p.reserved && !p.owner));
        CHECK(!p.rest.rests || p.rule.rests || p.rule.dead);
    }
    void pass()
    {
        if (!wanted && !a.rule.rests && !a.rule.dead && !b.rule.rests && !b.rule.dead) return;
        a.rule.wanted = b.rule.wanted = wanted;
        if (paced) { for (Port *p : {&a, &b}) if (int(time - p->lookAt) >= 0) { poll(*p); p->lookAt = time + p->rule.pace(); ++looks; } return; }
        poll(a);
        supply.step.look(second && wanted, calmA && calmB && Plug::empty(a.plugWord()) && Plug::empty(b.plugWord()), supply.held, time);
        poll(b);
    }
    void sleeps(bool on)
    {
        supply.held = on;
        const bool was = supply.step.up(time);
        CHECK(!was || supply.nominal);
        if (on) { a.sleep(); b.sleep(); } else { a.wakes(2); b.wakes(2); }
    }
    void run(unsigned ms)
    {
        const unsigned from = time;
        do { pass(); advance(50); } while (time - from < ms);
    }
    void ready()
    {
        wanted = true;
        run(10000);
        CHECK(!a.lowers && !a.writes);
    }
    void rest()
    {
        ready();
        pass();
        CHECK(a.rule.rests && a.reserved && a.hush && a.halted && !a.run);
        CHECK(a.regs[0] == (Port::original[0] & ~1u));
        CHECK(a.regs[1] == (Port::original[1] | 0x140));
        CHECK(a.regs[2] == (Port::original[2] | 0x20000));
    }
};

void Port::pause(unsigned ms) { m.advance(ms); }
unsigned Port::nowAt() const { return m.time; }
void Port::powers() const { CHECK(m.supply.nominal); }
void Supply::pause(unsigned ms) { m.advance(ms); }
bool Supply::mark(unsigned to)
{
    static const char *words[] = {"cx lower", "cx raise", "cx fine"};
    if (step.proven) return true;
    if (disk) note = words[to];
    m.advance(3);
    return disk;
}
// SupplyStep.h: one that is not answered leaves the wish at nominal, and the power processor may have taken it or not; never does.
unsigned Supply::low(bool down)
{
    ++votes;
    if (down && mute) { mute = false; nominal = false; m.advance(100); return 4; }
    if (never || silent) { if (silent) --silent; if (down) nominal = true; m.advance(100); return 4; }
    m.advance(1);
    nominal = !down;
    lows += down;
    return 0;
}
void Port::after(unsigned ms, void (*f)(Port &)) { actionAt = m.time + ms; action = f; }
bool Port::mark(unsigned to)
{
    CHECK(to < Rest::Steps);
    step = to;
    if (to == Rest::Wake) hush = false;
    if (rule.proven) return true;
    static const char *words[] = {"look", "lower", "halt", "phys", "wake", "fine"};
    const bool good = put(words[to]);
    if (atMark) atMark(*this);
    return good;
}
// It runs at once, and is at 3 when its first event has been delivered.
void Port::raise()
{
    suspendAt = haltAt = 0;
    // SurfaceXHCI::setPowerState(), UsbRestDriver::starts(): first the supply, then the service thread.
    (this == &m.a ? m.calmA : m.calmB) = false;
    for (unsigned i = 0; i < 3 && !m.supply.step.up(m.time); ++i) pause(100);
    hush = false;
    eventAt = m.time + upDelay;
}
void Port::settle()
{
    if (top() > 2) suspendAt = 0;
    else if (pm == 3 && !never && !suspendAt) suspendAt = m.time + downDelay;
}
// It waits for nothing.
int Port::wish(unsigned to)
{
    if (!pm) return -1;
    CHECK(to == 2 ? m.wanted && reserved && !owner : to == 3 && !hush);
    if (old) CHECK(floor(Ours, to));
    wishes[0] = to;
    if (!alone) wishes[1] = to;
    settle();
    if (to == 2) { ++lowers; return 0; }
    ++raises;
    if (pm != 1 && succeeds && raises >= succeeds && pm != 3 && !eventAt) raise();
    return 0;
}
void Port::plug(bool in)
{
    connected = in;
    made = false;
    pulled = madeAt;
    portsc[1] = in ? 1 : 0;
    changedAt = m.time;
    waitingSince = 0;
}
void Port::take()
{
    CHECK(!taken);
    taken = true;
    takeBy = m.time + 2000;
    if (!reserved) { owner = true; ++takes; }
}
void Port::tick(unsigned now)
{
    if (action && now == actionAt) { auto f = action; action = nullptr; f(*this); }
    if (m.publishing && now % 50 == 0 && now - changedAt >= 50) reported = connected;
    if (suspendAt && now == suspendAt) {
        suspendAt = 0;
        if (!connected) {
            pm = 2;
        }
    }
    if (haltAt && now == haltAt) { halted = true; haltAt = 0; }
    // Startup cannot finish until service() delivers the event.
    if (eventAt && now - eventAt < 0x80000000u && !hush) {
        ++delivered;
        eventAt = 0;
        pm = 3;
    }
    if (taken && !owner && (takeBy - now) % 5 == 0) {
        if (!reserved) { ++takes; owner = true; }
        else if (takeBy == now) { ++timeouts; taken = false; }
    }
    CHECK(!owner || (!rest.rests && !hush));
    CHECK(!hush || (reserved && !owner));
    if (!runs() || whole()) dirtySince = 0;
    else if (!dirtySince) dirtySince = now;
    CHECK(!dirtySince || now - dirtySince < 120);
    // Its first order needs a controller that runs; after that only the time counts.
    if (!madeAt && connected && !made && on() && floor(Macos, 2)) { madeAt = now + setUp; pulled = false; }
    if (madeAt && now == madeAt) { madeAt = 0; made = connected && !pulled; CHECK(floor(Macos, 0)); }
    if (connected && !made && !old && succeeds && pm >= 2) {
        if (!waitingSince) waitingSince = now;
        CHECK(now - waitingSince < 2000);
    } else waitingSince = 0;
}

static void looks()
{
    auto refuse = [](unsigned why, auto change) {
        Machine m;
        change(m.a);
        CHECK(m.a.rest.look() == why && !m.a.writes && !m.a.lowers && !m.a.raises);
        ++cases;
    };
    refuse(Why::Power, [](Port &p) { p.power = false; });
    refuse(Why::Kind, [](Port &p) { p.ip = ~0u; });
    refuse(Why::Kind, [](Port &p) { p.ports = 0; });
    refuse(Why::Kind, [](Port &p) { p.ports = 9; });
    refuse(Why::Kind, [](Port &p) { p.regs[0] &= ~0x1000; });
    refuse(Why::Busy, [](Port &p) { p.run = false; });
    refuse(Why::Busy, [](Port &p) { p.halted = true; });
    refuse(Why::Busy, [](Port &p) { p.pm = 2; });
    for (unsigned i = 1; i <= 2; ++i) for (unsigned bad : {0u, 0x80000010u})
        refuse(Why::Phy, [&](Port &p) { p.regs[i] = bad; });
    for (unsigned i = 0; i < 8; ++i) for (unsigned bit : {1u, 1u << 17})
        refuse(Why::Busy, [&](Port &p) { p.cap = 0x40; p.ports = 8; p.portsc[i] = bit; });
}

static void times()
{
    Machine m;
    Port &p = m.a;
    m.run(90000);
    CHECK(!p.reads && !p.lowers && !p.writes && !p.reserved && !p.rule.wanted);
    m.rest();
    m.wanted = false;
    m.run(30000);
    CHECK(!p.reserved && !p.hush && p.runs() && p.whole() && p.delivered == 1 && p.lowers == 1);
    ++cases;

    for (unsigned v = 0; v < 8; ++v) {
        Rule r;
        r.wanted = true;
        CHECK(r.next(v, 49999, 3, 49999) == Rule::Nothing);
        CHECK(r.next(v, 59999, 3, 59999) == Rule::Nothing);
        CHECK(r.next(v, 60000, 3, 60000) == (v == 1 ? Rule::Down : Rule::Nothing));
        ++cases;
    }
    // Freshness, trial, and retry deadlines across the wrap. A short trial
    // cannot pass just because the way back took the rest of its ten seconds.
    const unsigned start = ~0u - 500;
    // Exercise the live (not dead) branch separately from the driver's
    // actual went() call, which is covered by review("trial").
    Rule r;
    r.wanted = true;
    r.went(0, true, start);
    CHECK(r.next(1, start, 2, start + Rule::old - 1) == Rule::Nothing);
    CHECK(r.next(1, start, 2, start + Rule::old) == Rule::Up);
    CHECK(r.next(1, start + 9999, 2, start + 9999) == Rule::Nothing);
    CHECK(r.next(1, start + 10000, 2, start + 10000) == Rule::Up);
    r.came(0, start + 9999, start + 10499);
    CHECK(!r.proven);
    r.went(0, true, start);
    r.came(0, start + 10000, start + 10500);
    CHECK(r.proven);
    r.went(0, true, start);
    CHECK(r.next(1, start + 60000, 2, start + 60000) == Rule::Nothing);
    CHECK(r.next(1, start + 60000, 3, start + 60000) == Rule::Up);
    r.came(Why::Dead, start, start);
    CHECK(r.next(3, start, 2, start + 999) == Rule::Nothing);
    CHECK(r.next(3, start, 2, start + 1000) == Rule::Up);
    ++cases;
}

static void faults()
{
    for (unsigned drop : {2u, 3u}) for (unsigned succeeds : {1u, 3u}) {
        Machine m;
        Port &p = m.a;
        p.drop = drop;
        p.succeeds = succeeds;
        m.ready();
        m.pass();
        CHECK(p.why == Why::Kept && p.rule.failed && !p.hush);
        CHECK(p.reserved == (succeeds == 3));
        m.run(30000);
        CHECK(p.lowers == 1 && p.raises == succeeds && p.runs() && !p.reserved && p.whole());
        ++cases;
    }
    for (unsigned succeeds : {0u, 3u}) {
        Machine m;
        m.rest();
        Port &p = m.a;
        p.succeeds = succeeds;
        m.wanted = false;
        p.take();
        m.run(120000);
        CHECK(p.timeouts == 1 && !p.taken && !p.hush && p.whole() && p.rule.failed);
        if (succeeds) CHECK(p.raises == 3 && p.runs() && !p.reserved && !p.rule.dead);
        else CHECK(p.raises == 20 && p.rule.dead && p.reserved && !p.on());
        ++cases;
    }
    {
        Machine m;
        m.a.pm = 0;
        m.wanted = true;
        m.run(30000);
        CHECK(!m.a.reads && !m.a.lowers && m.a.wish(2) != 0);
        m.a.pm = 3;
        m.a.portsc[0] = 1u << 17;
        m.run(80000);
        CHECK(m.a.rule.looked == 5 && !m.a.lowers && !m.a.reserved);
        m.a.portsc[0] = 0;
        m.a.plug(true);
        m.run(200);
        m.a.plug(false);
        m.run(11000);
        CHECK(m.a.hush);
        ++cases;
    }
    for (bool silent : {false, true}) {
        Machine m;
        m.rest();
        if (silent) m.a.known = false;
        else m.publishing = false;
        m.run(30000);
        CHECK(m.a.raises == 1 && m.a.runs() && !m.a.reserved && !m.a.rule.proven);
        CHECK(!m.b.reads && !m.b.lowers);   // no answer since boot
        ++cases;
    }
    {
        Machine m;
        m.rest();
        m.a.sleep();
        m.a.plug(true);
        m.run(12000);
        CHECK(!m.a.raises && m.a.writes == 3 && m.a.hush);
        m.a.wakes(2);
        m.run(100);
        CHECK(m.a.runs() && m.a.whole() && !m.a.reserved);
        ++cases;
    }
}

static void changes()
{
    // A second socket can be held while the first rests. A router that
    // asks on the way back sees no grant until service has finished startup.
    for (unsigned delay : {1u, 7u, 16u}) {
        Machine m;
        m.a.haltDelay = delay;
        m.b.known = true;
        m.b.take();
        m.rest();
        m.a.upDelay = 500;
        m.a.atMark = [](Port &p) {
            if (p.step == Port::Rest::Wake) p.after(250, [](Port &q) { q.take(); });
        };
        m.a.plug(true);
        m.run(2300);
        CHECK(m.a.owner && m.b.owner && !m.b.lowers && m.a.delivered == 1);
        m.a.leave();
        m.b.leave();
        ++cases;
    }
    // A self-start can also complete safely after the registers are back,
    // before it is told to go to 3. No events can complete while hushed.
    {
        Machine m;
        m.rest();
        m.a.raise();
        m.a.hush = true;                // it began between the last look of down() and the word that nobody delivers any more
        m.advance(40);
        CHECK(!m.a.delivered);
        m.wanted = false;
        m.run(2000);
        CHECK(m.a.delivered == 1 && m.a.runs() && m.a.whole() && !m.a.reserved);
        ++cases;
    }
    // A connection in the last 50 ms before the look is visible only in
    // PORTSC. A processor that stops publishing cannot hide it forever.
    for (unsigned at = 9951; at <= 10000; ++at) {
        Machine m;
        m.a.after(at, [](Port &p) { p.plug(true); });
        m.ready();
        m.pass();
        CHECK(!m.a.lowers && m.a.why == Why::Busy && !m.a.reserved);
        m.a.plug(false);
        m.run(11000);
        CHECK(m.a.hush);
        m.publishing = false;
        m.a.plug(true);
        m.run(2500);
        CHECK(m.a.runs() && !m.a.reserved);
        ++cases;
    }
    // Last check before the three second timeout, and earlier suspends.
    for (unsigned down : {1u, 193u, 2984u}) {
        Machine m;
        m.a.downDelay = down;
        m.rest();
        m.a.plug(true);
        m.run(2100);
        CHECK(m.a.runs() && m.a.whole() && !m.a.reserved);
        ++cases;
    }
    // Sweep both sides of the halt, a whole poll interval, and a start that
    // takes half a second. Pull again during or after startup.
    for (unsigned up : {1u, 500u, 511u}) for (unsigned at = 24; at <= 110; ++at) {
        Machine m;
        Port &p = m.a;
        p.ip = 0x33320000;
        p.upDelay = up;
        m.ready();
        p.after(at + 1, [](Port &q) { q.plug(true); });
        m.run(2200);
        CHECK(!p.reserved && p.runs() && p.delivered == 1 && !p.rule.proven);
        p.plug(false);
        m.run(11000);
        CHECK(p.hush && p.lowers == 2);
        p.plug(true);
        p.after(1050, [](Port &q) { q.plug(false); });
        m.run(2200);
        CHECK(!p.connected && p.runs() && !p.reserved);
        ++cases;
    }
    for (unsigned at = 0; at <= 110; ++at) {
        Machine m;
        m.ready();
        Port &p = m.a;
        if (at) p.after(at, [](Port &q) { q.take(); }); else p.take();
        m.run(2500);
        CHECK(p.owner && p.takes == 1 && p.runs() && !p.reserved && !p.timeouts);
        p.leave();
        m.run(11000);
        CHECK(p.hush);
        ++cases;
    }
}

// Each was a fault of the first version, but for the last two.
static void review(const char *name)
{
    Machine m;
    Port &p = m.a;
    using Rest = Port::Rest;
    if (!strcmp(name, "trial")) {
        m.rest();
        m.run(10000);
        CHECK(!p.raises);
        m.run(12000);
        CHECK(p.rule.proven && p.raises == 1 && p.hush);
    } else if (!strcmp(name, "restart")) {
        // An early but successful wake, then an orderly shutdown. The next
        // serve() refuses any existing word except "fine".
        m.rest();
        p.plug(true);
        m.run(3000);
        CHECK(p.runs() && !p.rule.proven && !p.reserved);
        CHECK(!*p.note || !strcmp(p.note, "fine"));
    } else if (!strcmp(name, "note")) {
        m.ready();
        p.disk = false;
        m.pass();
        CHECK(!p.lowers && !p.writes);
    } else if (!strcmp(name, "attach")) {
        m.ready();
        p.after(1, [](Port &q) { q.plug(true); });
        m.pass();                          // macOS now has a reason to stay at 3
        CHECK(!p.writes && p.runs() && !p.rule.failed);
    } else if (!strcmp(name, "stays") || !strcmp(name, "turns") || !strcmp(name, "gone")) {
        p.never = !strcmp(name, "stays");
        p.turns = !strcmp(name, "turns");
        if (!strcmp(name, "gone")) p.atMark = [](Port &q) { if (q.step == Rest::Lower) q.pm = 0; };
        m.ready();
        m.pass();
        CHECK(!p.writes && p.why == (p.turns ? Why::Turns : Why::Stays));
    } else if (!strcmp(name, "sleep") || !strcmp(name, "raise")) {
        // Power changes during the synchronous "phys" disk write. Service
        // still delivers events until down() returns.
        p.atMark = [](Port &q) {
            if (q.step != Rest::Phys) return;
            if (!strcmp(scenario, "sleep")) q.sleep();
            else { q.raise(); q.pause(q.upDelay); }
        };
        m.ready();
        m.pass();
        CHECK(!p.writes);
    } else if (!strcmp(name, "wake") || !strcmp(name, "resume")) {
        m.rest();
        if (!strcmp(name, "resume")) { p.sleep(); m.run(2000); p.wakes(3); }
        p.raise();                        // event pending while service stands
        p.atMark = [](Port &q) { if (q.step == Rest::Wake) q.pause(20); };
        m.wanted = false;
        m.run(3000);
        CHECK(p.runs() && p.whole());
    } else if (!strcmp(name, "core")) {
        m.ready();
        p.drop = 1;
        m.pass();
        CHECK(!p.hush || !(p.regs[0] & 1));
    } else if (!strcmp(name, "phy3") || !strcmp(name, "phy2") || !strcmp(name, "restore-core")) {
        m.rest();
        p.drop = !strcmp(name, "phy3") ? 4 : !strcmp(name, "phy2") ? 5 : 6;
        p.plug(true);
        m.run(3000);
        CHECK(p.runs() && p.whole());
    } else if (!strcmp(name, "switch")) {
        m.b.known = true;
        m.ready();
        p.after(10, [](Port &q) { q.m.wanted = false; });
        m.pass();
        CHECK(!m.b.lowers);
    } else if (!strcmp(name, "retry")) {
        m.rest();
        m.wanted = false;
        // Event arrives 1 ms after up's 1500 ms.
        // By the next retry the controller is running with every word back.
        p.upDelay = 1501;
        m.run(5000);
        CHECK(p.runs() && !p.reserved);
    } else if (!strcmp(name, "late")) {
        m.rest();
        p.succeeds = 0;
        m.wanted = false;
        m.run(60000);
        p.raise();                         // independent recovery after last try
        m.run(500);
        CHECK(p.runs() && p.whole());
        p.take();
        m.run(2100);
        CHECK(!p.reserved && p.owner);
    } else if (!strcmp(name, "alone")) {
        // macOS's driver starts the controller for a reason of its own, and nobody has pulled or plugged anything: it gets its events.
        m.rest();
        p.raise();
        m.run(500);
        CHECK(p.on() && p.whole() && !p.reserved && !p.rule.failed);
    } else if (!strcmp(name, "moment")) {
        // The processor's word is a moment younger than the clock it is held against.
        Rule r;
        r.wanted = true;
        r.went(0, false, 100000);
        CHECK(r.next(1, 100203, 2, 100200) == Rule::Nothing);
    } else if (!strcmp(name, "system")) {
        // Asleep with the system on the way down, and no more tries used up for it.
        for (unsigned i = 0; i < 8; ++i) {
            p.atMark = [](Port &q) { if (q.step == Rest::Lower) q.sleep(); };
            m.wanted = true;
            m.run(13000);
            CHECK(!p.writes && !p.rule.failed && !p.hush);
            p.pm = 3; p.run = true; p.halted = false;
        }
        p.atMark = nullptr;
        m.run(13000);
        CHECK(p.hush && !p.rule.failed);
    } else {
        fprintf(stderr, "unknown case: %s\n", name);
        exit(2);
    }
}

// The second level: CX is low only while both rest, and at nominal before anything else happens, whatever goes wrong with the votes.
static void supplies()
{
    const auto ready = [](Machine &m) { m.b.known = true; m.wanted = m.second = true; m.run(45000); };
    {
        Machine m; m.b.known = true; m.wanted = true; m.run(120000);
        CHECK(!m.supply.votes && !*m.supply.note);                                          // at level 1 nobody votes
        m.second = true; m.run(3200); CHECK(!m.supply.nominal && m.supply.lows == 1 && !m.supply.step.proven);
        m.run(9000); CHECK(!m.supply.nominal);
        m.run(1200); CHECK(m.supply.nominal && m.supply.step.proven && !strcmp(m.supply.note, "cx fine"));
        m.run(3600000); CHECK(!m.supply.nominal && m.supply.lows == 2 && m.supply.votes == 3);   // then for as long as both rest
        m.second = false; m.run(100); CHECK(m.supply.nominal && m.a.hush && m.b.hush);      // back to level 1: the controllers rest on
        m.second = true; m.run(3200); m.wanted = false; m.run(200); CHECK(m.supply.nominal && m.a.on() && m.b.on());
        ++cases;
    }
    // A main clock that is not slow keeps it up, without an end to it: it is looked at again.
    { Machine m; m.b.known = true; m.wanted = m.second = true; m.supply.crystal = false; m.run(300000);
      CHECK(!m.supply.votes && !*m.supply.note && !m.supply.step.failed && m.supply.step.why == surface6::UsbSupply<Supply>::Clock && m.a.hush && m.b.hush);
      m.supply.crystal = true; m.run(3200); CHECK(!m.supply.nominal && !m.supply.step.why); ++cases; }
    // macOS's driver starts one by itself: the supply comes first, also when the answer takes its time, and it gets its events.
    for (const unsigned silent : {0u, 1u, 7u}) { Machine m; ready(m); m.run(12000); CHECK(!m.supply.nominal); m.supply.silent = silent; m.b.raise(); CHECK(m.supply.nominal && !m.b.hush); m.run(1000);
      CHECK(m.b.on() && m.b.whole() && m.b.delivered); ++cases; }
    // One way back after the trial is never confirmed, and the sockets stay empty: it is asked again until there is an answer.
    { Machine m; ready(m); m.run(12000); CHECK(m.supply.step.proven && !m.supply.nominal); m.supply.never = 1; m.supply.held = true; CHECK(!m.supply.step.up(m.time, false)); m.supply.held = false; m.run(5000);
      CHECK(!m.supply.nominal && m.supply.step.failed); m.supply.never = 0; m.run(1200); CHECK(m.supply.nominal && m.a.hush && m.b.hush); m.run(60000); CHECK(m.supply.nominal); ++cases; }
    // One that never rests keeps it up.
    { Machine m; m.b.known = true; m.b.never = true; m.wanted = m.second = true; m.run(300000); CHECK(!m.supply.votes && m.a.hush); ++cases; }
    // Plugged in at any moment, in either socket; also while it goes down, in the trial and at its end.
    for (const bool second : {false, true}) for (unsigned at = 1; at <= 14400; at += at < 400 ? 7 : 137) {
        Machine m; ready(m); CHECK(m.supply.step.proven || m.supply.lows);
        m.a.plug(true); m.run(300); m.a.plug(false); m.run(10300);
        Port &p = second ? m.b : m.a;
        m.a.actionAt = m.b.actionAt = 0;
        p.after(at, [](Port &q) { q.plug(true); });
        m.run(at + 2200);
        CHECK(p.on() && m.supply.nominal && !m.supply.step.failed);
        ++cases;
    }
    // Somebody takes the PHY.
    for (unsigned at = 1; at <= 140; at += 3) {
        Machine m; ready(m); m.run(12000); CHECK(!m.supply.nominal);
        m.b.after(at, [](Port &q) { q.take(); });
        m.run(at + 2300); CHECK(m.b.owner && m.supply.nominal); m.b.leave();
        ++cases;
    }
    // The system sleeps or ends: back before it does, and not again until it is awake.
    { Machine m; ready(m); m.run(12000); m.sleeps(true); CHECK(m.supply.nominal); m.run(60000); CHECK(m.supply.nominal); m.sleeps(false); m.run(16000); CHECK(!m.supply.nominal); ++cases; }
    // Told of it a while before macOS's driver is, and the power processor answers only the sixth time: there is no later look to rely on.
    { Machine m; ready(m); m.run(12000); m.supply.held = true; CHECK(m.supply.step.up(m.time)); m.run(60000); CHECK(m.supply.nominal && m.a.hush && m.b.hush && !m.supply.step.failed); ++cases; }
    { Machine m; ready(m); m.run(12000); m.supply.held = true; m.supply.silent = 5; CHECK(m.supply.step.up(m.time) && m.supply.nominal); m.run(60000); CHECK(m.supply.nominal && m.a.hush && m.b.hush); ++cases; }
    // No answer on the way down: no second try in this start. On the way back: nothing is touched until there is one.
    { Machine m; m.b.known = true; m.wanted = m.second = true; m.supply.silent = 1; m.run(200000); CHECK(m.supply.step.failed && m.supply.nominal && !m.supply.lows && m.a.hush); ++cases; }
    { Machine m; m.b.known = true; m.wanted = m.second = true; m.supply.mute = true; m.run(200000); CHECK(m.supply.step.failed && m.supply.nominal && m.supply.votes == 2 && m.a.hush); ++cases; }
    for (const unsigned silent : {1u, 5u, 19u, 20u, 45u}) {
        Machine m; ready(m); m.run(12000); CHECK(!m.supply.nominal);
        m.supply.silent = silent; m.a.succeeds = 0;             // the model's limit of two seconds is not for this
        m.a.plug(true);
        for (unsigned i = 0; i < 200 && m.supply.silent; ++i) { CHECK(!m.a.raises || m.a.raises == 1); m.run(50); }
        m.a.succeeds = 1; m.run(4000);
        CHECK(m.a.on() && m.supply.nominal && m.supply.step.failed);
        m.a.plug(false); m.run(60000); CHECK(m.supply.nominal);
        ++cases;
    }
    { Machine m; ready(m); m.run(12000); m.supply.never = 1; m.a.succeeds = 0; m.a.plug(true); const unsigned raises = m.a.raises; m.run(60000); CHECK(m.a.raises == raises && m.a.hush && m.b.hush && !m.supply.nominal); ++cases; }
    // A word that cannot be written: not begun, or not trusted.
    { Machine m; m.b.known = true; m.wanted = m.second = true; m.supply.disk = false; m.run(100000); CHECK(!m.supply.votes && m.supply.step.failed); ++cases; }
    { Machine m; ready(m); m.a.plug(true); m.run(300); CHECK(m.supply.nominal); m.a.plug(false); Machine n; n.b.known = true; n.wanted = n.second = true; while (n.supply.nominal) n.run(50); n.supply.disk = false; n.run(60000);
      CHECK(n.supply.nominal && n.supply.step.failed && !n.supply.step.proven && n.supply.lows == 1); ++cases; }
}

// What was measured on the Surface with 27.3-1.1.8, when only one of the two was told, and that it goes with both.
static void wishes()
{
    using Why = surface6::UsbWhy;
    Machine m; m.a.alone = m.b.alone = true; m.b.known = true; m.wanted = true; m.run(120000);
    for (Port *p : {&m.a, &m.b})
        CHECK(p->rule.failed && p->why == Why::Stays && p->step == Port::Rest::Done && p->pm == 3 && p->on() && !p->writes && !p->rest.rests && p->seenWishes == 0x23u);
    ++cases;
    Machine n; n.b.known = true; n.wanted = true; n.run(120000);
    CHECK(n.a.hush && n.b.hush && n.a.pm == 2 && n.a.seenWishes == 0x22 && n.a.rule.proven && !n.a.rule.failed);
    n.a.plug(true); n.run(2000); CHECK(n.a.on() && n.a.wishes[1] == 3 && n.b.hush);
    n.wanted = false; n.run(2000); CHECK(n.b.on() && n.b.wishes[0] == 3 && n.b.wishes[1] == 3);
    ++cases;
    // As the kernel prints them: on the Surface with 27.3-1.1.8, on a Mac's empty controller, on its way, and what is none of it.
    using W = surface6::UsbWishes;
#define IS(name, v) "<key>" name "</key><integer size=\"32\" ID=\"7\">" v "</integer>"
    CHECK(W::all("<dict ID=\"1\">" IS("DevicePowerState", "0x3") IS("CurrentPowerState", "0x3") IS("CapabilityFlags", "0x8000") IS("MaxPowerState", "0x3") IS("DriverPowerState", "0x3") "</dict>") == 0x33f3);
    CHECK(W::all("<dict>" IS("ChildrenPowerState", "0x2") IS("DevicePowerState", "0x0") IS("CurrentPowerState", "0x2") IS("DriverPowerState", "0x0") "</dict>") == 0x0022);
    CHECK(W::all("<dict>" IS("DevicePowerState", "0x2") IS("DriverPowerState", "0x2") IS("DesiredPowerState", "0x2") IS("CurrentPowerState", "0x3") "</dict>") == 0x22f2);
    CHECK(W::all("") == 0xffff && W::all("<key>DevicePowerState</key>") == 0xffff && W::all("<key>DevicePowerState</key><integer>0x</integer>") == 0xffff && W::all("<key>DevicePower") == 0xffff);
    CHECK(W::of("<dict>" IS("CapabilityFlags", "0x8000") "</dict>", "CapabilityFlags") == W::none);
#undef IS
    ++cases;
}

// What a socket is for: that macOS sets up what is plugged into it, before, in and after every kind of rest.
static void devices()
{
    // Measured with 27.3-1.1.22. In the trial of ten seconds, long after it, and with the rest over and switched off: the controller runs, nothing has failed, and there is no device.
    for (unsigned when : {13000u, 45000u, 300000u}) for (const bool off : {false, true}) {
        Machine m; Port &p = m.a; p.old = true; m.wanted = true; m.run(when);
        CHECK(p.lowers);
        if (off) { m.wanted = false; m.run(1000); }
        p.plug(true); m.run(30000);
        CHECK(p.on() && p.whole() && !p.rule.failed && !p.made && p.has == Port::Ours);
        p.plug(false); m.run(500); p.plug(true); m.run(5000); CHECK(!p.made);      // plugged in once more: no difference
        ++cases;
    }
    // Now: at any of these moments, and again and again. TICK() holds each to two seconds.
    for (const unsigned when : {1000u, 9990u, 10020u, 13000u, 20010u, 20030u, 45000u, 300000u}) for (const bool off : {false, true}) {
        Machine m; Port &p = m.a; m.wanted = true; m.run(when);
        if (off) { m.wanted = false; m.run(1000); }
        for (unsigned i = 0; i < 4; ++i) {
            p.plug(true); m.run(2100); CHECK(p.made && p.on() && p.whole() && p.has == Port::Nobody && p.wishes[0] == 0 && p.wishes[1] == 3);
            m.run(20000); CHECK(p.made && p.on());
            p.plug(false); m.run(i % 2 ? 300 : 35000); CHECK(i % 2 || off || p.hush);
        }
        CHECK(!p.rule.failed);
        ++cases;
    }
    // Pulled out while macOS sets it up, which it goes on with for 15 seconds: the controller may rest meanwhile, and what comes of it does not disturb the rest or the next device.
    for (const unsigned held : {3000u, 9000u, 10040u, 15000u, 40000u}) {
        Machine m; Port &p = m.a; m.wanted = true; m.run(45000);
        p.setUp = held; p.plug(true); m.run(500); CHECK(p.has == Port::Macos);
        p.plug(false); m.run(45000); CHECK(p.hush && p.has == Port::Nobody && p.wishes[1] == 2 && p.pm == 2);
        p.setUp = 40; p.plug(true); m.run(2000); CHECK(p.made && p.on());
        ++cases;
    }
}

// The run bit: taken once macOS's driver is at 2, back right behind the PHYs and before that driver goes to 3, and never touched while the system sleeps.
static void halts()
{
    {
        Machine m;
        m.rest();
        CHECK(m.a.stops == 1 && !m.a.starts);
        m.a.atMark = [](Port &p) { CHECK(p.step != Port::Rest::Done || (p.on() && p.starts == 1)); };
        m.a.plug(true);
        m.run(1000);
        CHECK(m.a.on() && m.a.starts == 1 && !m.a.rest.stopped && m.a.portsc[1]);
        ++cases;
    }
    // One that takes longer to halt than it may: given up, waited for, and started again, never before it stands.
    for (unsigned delay : {99u, 130u, 180u}) {
        Machine m;
        m.a.haltDelay = delay;
        m.ready();
        m.pass();
        CHECK((delay == 99) == !m.a.why && (m.a.why == Why::Turns) == m.a.rule.failed && m.a.stops == 1);
        m.wanted = false;
        m.run(3000);
        CHECK(m.a.on() && m.a.whole() && !m.a.reserved && m.a.starts == 1);
        ++cases;
    }
    // The system sleeps and wakes in between: macOS's driver starts it, and we do not.
    {
        Machine m;
        m.rest();
        m.a.sleep();
        m.run(5000);
        m.a.wakes(2);
        m.run(2000);
        CHECK(m.a.on() && m.a.whole() && !m.a.starts && !m.a.rest.stopped && !m.a.reserved);
        ++cases;
    }
    // At the last moment before the run bit is taken it is told to start, or to go to sleep, or something is plugged in: the bit stays as it is.
    for (unsigned what = 0; what < 3; ++what) {
        Machine m;
        static unsigned which; which = what;
        m.a.atMark = [](Port &p) { if (p.step == Port::Rest::Halt) p.atHold = [](Port &q) {
            if (which == 2) q.plug(true); else { q.told = which ? 1 : 3; if (!which) q.raise(); } }; };
        m.ready();
        m.pass();
        CHECK(!m.a.stops && !m.a.writes && !m.a.rest.stopped && m.a.why == Why::Busy && !m.a.rule.failed);
        ++cases;
    }
    // One that halts late, and the system goes to sleep while that is waited for: the bit is macOS's from then on.
    {
        Machine m;
        m.a.haltDelay = 150;
        m.ready();
        m.a.after(24 + 120, [](Port &p) { p.told = 1; p.sleep(); });
        m.pass();
        m.run(200);
        CHECK(m.a.stops == 1 && !m.a.starts && !m.a.run && m.a.pm == 1);
        ++cases;
    }
    // At the pace of the driver's threads: ten looks a second while it rests, and two with something in the socket; a plug is there in a third of a second at any moment.
    for (unsigned at = 1; at <= 400; at += 7) {
        Machine m;
        m.paced = m.wanted = true;
        m.run(45000);
        CHECK(m.a.rule.rests && m.a.rule.proven);
        const unsigned looks = m.looks;
        m.run(10000);
        CHECK(m.looks - looks <= 125);
        m.a.after(at, [](Port &p) { p.plug(true); });
        m.run(at + 300);
        CHECK(m.a.on() && m.a.whole() && !m.a.reserved);
        const unsigned then = m.looks;
        m.run(10000);
        CHECK(m.looks - then <= 45);
        ++cases;
    }
    // Plugged in between the word on the disk and the run bit: it is left alone.
    {
        Machine m;
        m.a.atMark = [](Port &p) { if (p.step == Port::Rest::Halt) p.plug(true); };
        m.ready();
        m.pass();
        CHECK(!m.a.stops && m.a.why == Why::Busy && m.a.on() && !m.a.rule.failed);
        ++cases;
    }
}

int main()
{
    scenario = "wishes";
    wishes();
    scenario = "default";
    looks();
    times();
    faults();
    changes();
    halts();
    scenario = "devices";
    devices();
    scenario = "default";
    for (const char *name : {"trial", "restart", "note", "attach", "stays", "turns", "gone", "sleep", "raise", "wake", "resume", "core", "phy3", "phy2", "restore-core", "switch", "retry",
                             "late", "alone", "moment", "system"}) { scenario = name; review(name); ++cases; }
    scenario = "supply";
    supplies();
    printf("rest: %u cases\n", cases);
}
