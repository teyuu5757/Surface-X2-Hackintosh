// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/usb/UsbPace.h: when a USB host is looked at less often, what the first word of a device waits then, that whoever asks a device for something waits no longer than with a look each
// millisecond, and that no doorbell is lost, wherever it falls.
#include "../../drivers/usb/UsbPace.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <functional>
#include <vector>
using namespace surface6;

// The host's thread and the time, in us. A timer comes an eighth later than asked, 1 ms at most, as the kernel's may for its own threads (arm_timer.c).
struct World {
    UsbPace p;
    uint64_t now = 40000000;
    UsbPorts ports = UsbPorts::Taken;
    bool on = true, wakes = false;
    struct Event { uint64_t at; unsigned from; };       // a device has something; FROM: the interrupter
    std::vector<Event> events;
    std::vector<uint64_t> bells;                        // macOS rings for a device
    unsigned looks = 0, worst = 0, lost = 0;
    uint64_t due = 0;
    std::function<void(int)> between = [](int) {};      // 0 before arm, 1 behind it, 2 in front of block
    static uint64_t slack(unsigned ms) { return ms * 1000 + std::min(ms * 125u, 1000u); }
    struct Io {
        World &w;
        void pause() { w.pass(w.now + slack(1)); }
        void arm(unsigned ms) { w.between(0); w.due = w.now + slack(ms); w.armed = true; w.rang = false; w.between(1); }
        void cancel() { assert(w.armed); w.armed = false; }
        bool block()
        {
            assert(w.armed);
            w.between(2);
            if (!w.rang) w.pass(w.due);
            w.armed = false;
            const bool out = !w.rang;
            w.rang = false;
            return out;
        }
        uint32_t us() { return uint32_t(w.now); }
    };
    bool armed = false, rang = false;
    void ring(unsigned slot = 1, unsigned target = 2)
    {
        if (p.bell(slot, target)) { if (armed) rang = true; else ++lost; }          // a wakeup that finds nobody
    }
    void pass(uint64_t until)
    {
        while (!bells.empty() && bells.front() <= until) {
            now = std::max(now, bells.front());
            bells.erase(bells.begin());
            ring();
            if (rang) return;
        }
        now = until;
    }
    unsigned look()
    {
        unsigned came = 0;
        ++looks;
        while (!events.empty() && events.front().at <= now) {
            worst = std::max(worst, unsigned(now - events.front().at));
            came |= 1u << events.front().from;
            events.erase(events.begin());
        }
        const unsigned ms = p.rest(ports, came, wakes, on, unsigned(now / 1000));
        p.wait(Io{*this}, ms);
        return ms;
    }
    void run(uint64_t us) { for (const uint64_t end = now + us; now < end;) look(); }
};

static void ports()
{
    unsigned regs[0x500 / 4] = {0x01200020};
    unsigned *port = regs + (0x20 + 0x400) / 4;
    port[0] = port[4] = 0x2a0;                                          // powered, nothing there
    assert(usbPorts(regs, 2) == UsbPorts::Empty && usbPorts(regs, 0) == UsbPorts::Stirs);
    for (unsigned which : {0u, 4u}) {
        for (unsigned link = 0; link < 16; ++link) {
            port[which] = 0x603 | link << 5;                            // enabled at high speed
            assert(usbPorts(regs, 2) == (link <= 3 ? UsbPorts::Taken : UsbPorts::Stirs));
        }
        for (unsigned bit : {1u << 4, 1u << 17, 1u << 21}) for (unsigned sc : {0x2a0u, 0x603u}) {
            port[which] = sc | bit;
            assert(usbPorts(regs, 2) == UsbPorts::Stirs);
        }
        port[which] = 0x2a0;
    }
    const struct Gone { unsigned operator[](unsigned) const { return ~0u; } } gone{};
    assert(usbPorts(gone, 2) == UsbPorts::Stirs);
}

static void rule()
{
    // Until a device's doorbell has been heard, in the first half minute, with the switch off, and while a port is being woken: each millisecond.
    World w;
    w.run(5000000);
    assert(!w.p.slow && w.looks > 4400);
    w.ring(0, 0);                                                       // the controller's own commands prove nothing
    w.run(5000000);
    assert(!w.p.slow && !w.p.trusted);
    w.ring();
    w.now = 20000000;
    w.p.pace.last = 1;
    w.run(9000000);
    assert(!w.p.slow);
    w.now = 50000000;
    w.on = false;
    w.run(2000000);
    assert(!w.p.slow);
    w.on = w.wakes = true;
    w.run(2000000);
    assert(!w.p.slow);
    w.wakes = false;
    w.ports = UsbPorts::Stirs;
    w.run(2000000);
    assert(!w.p.slow);
    // Quiet: 1 ms for a second, 4 ms until the third is over, then 8.
    w.ports = UsbPorts::Taken;
    w.events = {{w.now, 1}};
    const uint64_t from = w.now;
    for (unsigned last = 1; w.now < from + 5000000;) {
        const uint64_t since = (w.now - from) / 1000;
        const unsigned ms = w.look();
        assert(ms == (since < 1000 ? 1u : since < 3000 ? 4u : 8u) && ms >= last);
        last = ms;
    }
    // A second of it is 112 looks. The first word waits 9 ms at most, and is one that came late.
    unsigned before = w.looks;
    w.run(1000000);
    assert(w.looks - before >= 110 && w.looks - before <= 125);
    const unsigned late = w.p.late;
    w.worst = 0;
    w.events = {{w.now + 1, 1}};
    w.look();
    w.look();
    assert(w.events.empty() && w.worst <= 9000 && w.worst > 8000 && w.p.late == late + 1 && w.p.longest == 9000);
    assert(w.look() == 1);
    w.events = {{w.now, 1}};
    w.look();
    assert(w.events.empty() && w.p.late == late + 1);                   // found at the next of the quick looks: not late
    // Nothing in the ports: as before, whoever rings.
    w.ports = UsbPorts::Empty;
    const unsigned slow = w.p.slow;
    w.ring();
    for (unsigned i = 0; i < 100; ++i) assert(w.look() == 20);
    assert(w.p.slow == slow && w.p.longest == 9000);
}

// Something that a device says every now and then: how long it waits at most.
static unsigned devices(unsigned every, unsigned from, unsigned us)
{
    World w;
    w.ring();
    w.run(4000000);
    w.worst = 0;
    w.look();
    for (uint64_t t = w.now + 5000; t < w.now + us; t += every) w.events.push_back({t, from});
    w.events.front().at = w.now;                                        // the first one is not what is asked here
    w.run(us);
    assert(w.events.empty());
    return w.worst;
}

// A disk that is asked now and then, and answers. Found as soon as with a look each millisecond.
static void disk()
{
    for (unsigned gap : {3000u, 50000u, 150000u, 1400000u, 6000000u}) for (unsigned answer : {100u, 900u, 7000u, 150000u, 900000u, 1500000u, 4000000u}) {
        unsigned most[2];
        for (bool on : {false, true}) {
            World w;
            w.ring();
            w.on = on;
            w.run(4000000);
            w.worst = 0;
            uint64_t t = w.now + 777;
            for (unsigned i = 0; i < 20; ++i, t += std::max(gap, answer) + 333) { w.bells.push_back(t); w.events.push_back({t + answer, 1}); }
            w.run(t - w.now + 100000);
            assert(w.events.empty() && w.bells.empty() && !w.lost);
            assert(!on || gap < 6000000 || w.p.woken >= 20);
            most[on] = w.worst;
        }
        // Within a second as before, and after that within half a percent of what it took the disk.
        assert(most[0] <= 1125 && most[1] <= (answer < 1000000 ? 1125 : answer / 200));
    }
}

// A doorbell at each place of the way into the rest: between the look and the rest, in front of the waiting, behind it. The thread never sleeps it out.
static void nothing_lost()
{
    for (int place = -1; place < 3; ++place) {
        World w;
        w.ring();
        w.run(4000000);
        const uint64_t from = w.now;
        bool done = false;
        // The controller's own commands count as much: whoever gives one waits for its end.
        w.between = [&](int here) { if (here == place && !done) { done = true; w.ring(0, 0); } };
        const unsigned ms = w.p.rest(w.ports, 0, false, true, unsigned(w.now / 1000));
        assert(ms == 8);
        if (place < 0) { w.ring(0, 0); done = true; }
        w.p.wait(World::Io{w}, ms);
        assert(done && w.now == from && !w.p.slept);
        assert(w.look() == 1);                                          // and now it looks often
        assert(!w.p.rests);
    }
}

int main()
{
    ports();
    rule();
    // Typing, a mouse, sound: as before. A word every two seconds finds it at 4 ms, a rare one at 8.
    assert(devices(8000, 1, 2000000) <= 1125 && devices(10000, 2, 2000000) <= 1125 && devices(900000, 1, 6000000) <= 1125);
    assert(devices(2000100, 1, 9000000) > 1125 && devices(2000100, 1, 9000000) <= 4500 && devices(5000100, 1, 40000000) > 4500 && devices(5000100, 1, 40000000) <= 9000);
    disk();
    nothing_lost();
    // For weeks: the milliseconds go around.
    World w;
    w.ring();
    w.now = (4294967296ull - 20000) * 1000;
    w.run(8000000);
    for (const uint64_t end = w.now + 72000000; w.now < end;) {
        const uint64_t ms = w.now / 1000 % 4294967296ull;
        assert(w.look() == (ms < 30000 ? 1 : 8));                       // the first half minute comes again
    }
    for (unsigned i = 0; i < 200; ++i, w.now += 600000000) assert(w.look() == 8);
    puts("PASS USB looks: seldom when it is quiet, at once when macOS asks, 9 ms at most for the first word of a device");
}
