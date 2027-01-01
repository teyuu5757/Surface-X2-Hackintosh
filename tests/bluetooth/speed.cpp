// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// BluetoothSpeed.h against controllers that take the order to change in every way that is known or can be feared. What counts: both sides
// always end at the same speed, and the system gets its answer to a reset.
#include "../../drivers/bluetooth/BluetoothSpeed.h"
#include <cassert>
#include <cstdio>
#include <deque>
#include <vector>
using surface6::BluetoothSpeed;

struct Controller {
    enum Order { Takes, TakesSilently, TakesWithVendorEvent, TakesLate, Refuses, Ignores, TakesOnce };
    unsigned baud = 115200;
    Order order = Takes;
    unsigned onReset = BluetoothSpeed::Stays;
    bool chatty = false, dead = false;
    unsigned orders = 0;
    uint8_t resetStatus = 0;
    unsigned late = 200000;     // us; Linux gives the slowest of this family 300 ms
};
struct Byte { uint64_t at; unsigned baud; uint8_t value; };
struct Port {
    Controller &c;
    uint64_t time = 0;
    unsigned baud = 115200, seed = 1, broken = 0;       // BROKEN: this change of the engine's speed and those after it fail
    bool flows = true;
    uint64_t lateAt = 0;                                // the controller changes only then
    unsigned lateTo = 0;
    std::vector<uint8_t> in;                            // what the controller has understood of a frame
    std::deque<Byte> out;
    explicit Port(Controller &x) : c(x) {}
    unsigned some(unsigned n) { seed = seed * 1103515245 + 12345; return (seed >> 16) % n; }
    uint64_t us() { return time; }
    void wait(uint64_t elapsed)
    {
        time += elapsed < 3000 ? 3 : 1000;
        if (lateAt && time >= lateAt) { c.baud = lateTo; lateAt = 0; }
    }
    bool speed(bool fast)
    {
        if (broken && !--broken) { broken = 1; return false; }
        while (!out.empty() && out.front().at <= time) out.pop_front();     // as sam::Uart: what was not read yet is gone
        baud = fast ? 3200000 : 115200;
        return true;
    }
    // Told to be silent, the controller keeps what it has to say until it may.
    std::vector<uint8_t> kept;
    void flow(bool on)
    {
        flows = on;
        if (!on) return;
        const auto all = kept;
        kept.clear();
        say(all, 5);
    }
    void say(std::vector<uint8_t> bytes, unsigned after = 300)
    {
        if (!flows) { kept.insert(kept.end(), bytes.begin(), bytes.end()); return; }
        uint64_t at = time + after;
        for (auto b : bytes) out.push_back({at += 10000000 / c.baud + 1, c.baud, b});
    }
    void complete(uint8_t a, uint8_t b, uint8_t status, std::vector<uint8_t> more = {})
    {
        std::vector<uint8_t> e{4, 0x0e, uint8_t(4 + more.size()), 1, a, b, status};
        e.insert(e.end(), more.begin(), more.end());
        say(e);
    }
    void obey()
    {
        if (in[1] == 1 && in[2] == 0x10) complete(1, 0x10, 0, {12, 0, 0, 12, 29, 0, 1, 0});
        if (in[1] == 3 && in[2] == 0x0c) {
            if (c.onReset == BluetoothSpeed::FallsBefore) c.baud = 115200;
            complete(3, 0x0c, c.resetStatus);
            if (c.onReset == BluetoothSpeed::FallsAfter) c.baud = 115200;
        }
        if (in[1] == 0x48 && in[2] == 0xfc) {
            assert(!flows);                                     // nobody may talk while the speeds differ
            ++c.orders;
            const unsigned to = in[4] == 0x11 ? 3200000 : 115200;
            const bool refuses = c.order == Controller::Refuses || (c.order == Controller::TakesOnce && c.orders > 1 && to > 115200);
            if (refuses) complete(0x48, 0xfc, 1);
            else if (c.order == Controller::TakesLate) { lateAt = time + c.late; lateTo = to; }
            else if (c.order != Controller::Ignores) {
                c.baud = to;
                if (c.order == Controller::TakesWithVendorEvent) say({4, 0xff, 2, 0x92, 0});
                else if (c.order != Controller::TakesSilently) complete(0x48, 0xfc, 0);
            }
        }
        if (c.chatty) say({4, 0x3e, 3, 2, 0, 0});
    }
    bool send(const uint8_t *p, unsigned n)
    {
        assert(n <= 64);
        time += n * 10000000ull / baud + 1;
        if (c.dead) return true;
        if (baud != c.baud) { in.clear(); return true; }        // noise, and it finds the start of the next frame again
        in.insert(in.end(), p, p + n);
        while (in.size() >= 4 && in.size() >= 4u + in[3]) {
            assert(in[0] == 1);
            const unsigned size = 4u + in[3];
            std::vector<uint8_t> frame(in.begin(), in.begin() + size), rest(in.begin() + size, in.end());
            in = frame; obey(); in = rest;
        }
        return true;
    }
    int read(uint8_t &v)
    {
        if (!flows || out.empty() || out.front().at > time) return 0;
        const Byte b = out.front();
        out.pop_front();
        if (b.baud == baud) { v = b.value; return 1; }
        if (some(3) == 0) return -1;
        v = uint8_t(some(4) ? some(256) : 4);               // at the wrong speed anything can come, the start of an event too
        return 1;
    }
};

static bool together(const BluetoothSpeed &s, const Port &p) { return s.now == p.c.baud && s.now == p.baud; }

int main()
{
    unsigned cases = 0, quick = 0;
    for (unsigned order = 0; order <= Controller::TakesOnce; ++order)
        for (unsigned reset = BluetoothSpeed::Stays; reset <= BluetoothSpeed::FallsBefore; ++reset)
            for (unsigned chatty = 0; chatty < 2; ++chatty)
                for (unsigned seed = 1; seed < 9; ++seed) {
                    Controller c;
                    c.order = Controller::Order(order); c.onReset = reset; c.chatty = chatty; c.resetStatus = seed & 1 ? 0 : 0x1f;
                    Port p(c);
                    p.seed = seed;
                    BluetoothSpeed s;
                    s.now = s.found = s.slow;                   // as after the first questions at 115200
                    const bool raised = s.raise(p);
                    assert(together(s, p));
                    const bool can = order != Controller::Refuses && order != Controller::Ignores;
                    assert(raised == can && s.now == (can ? s.fast : s.slow) && s.refused == !can);
                    if (can && order != Controller::TakesSilently && order != Controller::TakesLate)
                        assert(s.answer == (order == Controller::TakesWithVendorEvent ? s.Vendor : s.Complete));
                    assert(s.settle(p) && together(s, p));
                    if (can) assert(s.reset == reset);
                    const bool stays = can && (reset == BluetoothSpeed::Stays || order != Controller::TakesOnce);
                    assert(s.now == (stays ? s.fast : s.slow) && !s.lost);
                    assert(p.time < 4500000);                   // of the start
                    // The system resets it again and again.
                    for (unsigned i = 0; i < 3; ++i) {
                        const uint8_t ask[] = {1, 3, 0x0c, 0};
                        const bool again = s.again();
                        assert(again == (stays && reset != BluetoothSpeed::Stays));
                        const uint64_t from = p.time;
                        assert(p.send(ask, 4));
                        if (again) {
                            uint8_t e[7];
                            s.renew(p, e);
                            assert(e[0] == 4 && e[1] == 0x0e && e[4] == 3 && e[5] == 0x0c);
                            // An event cut in two by the change of speed can swallow the answer; the system then hears that all is well.
                            assert(e[6] == c.resetStatus || (chatty && !e[6]));
                            assert((p.time - from < 1500000 || order == Controller::TakesLate) && s.resets == i + 1);   // the system waits two seconds
                        } else assert(s.hear(p, 0x0c03, 100) == s.Complete);
                        assert(together(s, p));
                    }
                    s.lower(p);
                    assert(together(s, p) && s.now == s.slow);
                    ++cases; quick += stays;
                }
    // A start before this one has left it at the high speed; the first questions got no answer.
    for (unsigned reset = BluetoothSpeed::Stays; reset <= BluetoothSpeed::FallsBefore; ++reset) {
        Controller c; c.baud = 3200000; c.onReset = reset;
        Port p(c);
        BluetoothSpeed s;
        assert(s.search(p) && s.found == s.fast && s.now == s.slow && together(s, p));
        assert(s.raise(p) && s.settle(p) && together(s, p) && s.now == s.fast);
    }
    {   // Later than anybody waits: it is not where it was, and is found where it was told to go.
        Controller c; c.order = Controller::TakesLate; c.late = 620000;
        Port p(c); BluetoothSpeed s;
        s.now = s.slow;
        assert(s.raise(p) && together(s, p) && !s.lost);
    }
    {   // It was only slow to answer.
        Controller c; Port p(c); BluetoothSpeed s;
        assert(s.search(p) && s.found == s.slow && together(s, p));
    }
    {   // It is there at neither: the line is left as it was found.
        Controller c; c.dead = true; Port p(c); BluetoothSpeed s;
        assert(!s.search(p) && !s.now && p.baud == 115200 && !s.raise(p) && !s.settle(p) && !s.again());
    }
    // The engine of the tablet itself does not follow, at any point.
    for (unsigned at = 1; at < 5; ++at) {
        Controller c; Port p(c); BluetoothSpeed s;
        s.now = s.slow; p.broken = at;
        (void)s.raise(p);
        assert(!s.now || s.now == p.baud);
    }
    printf("PASS %u controllers, %u of them fast to the end\n", cases, quick);
}
