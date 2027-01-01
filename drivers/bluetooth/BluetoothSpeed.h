// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// How fast the serial line to the Bluetooth controller is. The firmware of the tablet has started the controller and left it at 115200
// baud, about 90 kbit/s of data: enough for a mouse, not for headphones (a stereo stream takes 330). 3.2 Mbaud is what Windows sets by the
// controller's own table (tag 17 of hmtnv20.bin) and upstream by the same command as here (X1EQcaBt.c, 0xfc48).
//
// Upstream loads its table into the controller, so that its speed stays after an HCI Reset. Nothing is loaded here. Whether this
// controller keeps the speed is tried once, before the system gets it, and if it does not, the speed is set again after every reset.
// Whatever fails, the line goes back to 115200, at which the controller is known to work.
//
// Port is sam::Uart<..., true>, or the model of the tests.
#pragma once
#include <stdint.h>

namespace surface6 {
struct BluetoothSpeed {
    enum Answer : unsigned { None, Complete, Vendor };
    enum Reset : unsigned { Untried, Stays, FallsAfter, FallsBefore };  // the answer to a reset comes at the old speed, or already at 115200
    static constexpr unsigned slow = 115200, fast = 3200000;

    unsigned now = 0;               // of both sides; 0: the controller has been lost
    unsigned found = 0;             // at which it answered when the driver came
    unsigned answer = None;         // to the order to change
    unsigned reset = Untried;
    unsigned raised = 0, refused = 0, resets = 0, lost = 0, garbage = 0;
    uint8_t status = 0;             // of the last command that was answered

    // One command's answer, whatever else comes in between.
    template<class Port> unsigned hear(Port &p, unsigned op, unsigned ms)
    {
        uint8_t head[7]{};
        unsigned at = 0, size = 0;
        const uint64_t from = p.us();
        for (unsigned i = 0; i < 400000 && p.us() - from < uint64_t(ms) * 1000; ++i) {
            uint8_t v = 0;
            const int n = p.read(v);
            if (n < 0) { ++garbage; at = 0; continue; }
            if (!n) { p.wait(p.us() - from); continue; }
            if (!at && v != 4) { garbage += v < 0xfc; continue; }
            if (at < sizeof(head)) head[at] = v;
            if (++at == 3) size = 3u + v;
            if (at < 3 || at < size) continue;
            at = 0;
            if (head[1] == 0xff && head[2] && head[3] == 0x92 && op == 0xfc48) return Vendor;
            if (head[1] != 0x0e || head[2] < 4 || unsigned(head[4] | head[5] << 8) != op) continue;
            status = head[6];
            return Complete;
        }
        return None;
    }
    template<class Port> static void rest(Port &p, unsigned us)
    {
        const uint64_t from = p.us();
        while (p.us() - from < us) p.wait(p.us() - from);
    }
    template<class Port> static void clear(Port &p)
    {
        uint8_t v;
        for (unsigned i = 0; i < 4096 && p.read(v); ++i) {}
    }
    // Read Local Version, which changes nothing.
    template<class Port> bool alive(Port &p)
    {
        const uint8_t ask[] = {1, 1, 0x10, 0};
        for (unsigned i = 0; i < 3; ++i) {
            clear(p);
            if (p.send(ask, sizeof(ask)) && hear(p, 0x1001, 150) == Complete && !status) return true;
        }
        return false;
    }
    template<class Port> bool answers(Port &p, unsigned at)
    {
        if (!p.speed(at == fast)) return false;
        rest(p, 2000);
        if (!alive(p)) return false;
        now = at;
        return true;
    }
    // From NOW to the other one.
    template<class Port> bool change(Port &p, unsigned to)
    {
        const uint8_t order[] = {1, 0x48, 0xfc, 1, uint8_t(to == fast ? 0x11 : 0)};
        const unsigned from = now;
        p.flow(false);
        bool ok = p.send(order, sizeof(order));
        rest(p, 1000);
        ok = p.speed(to == fast) && ok;
        p.flow(true);
        if (ok) {
            answer = hear(p, 0xfc48, 150);
            rest(p, 10000);
            if (alive(p)) { now = to; return true; }
        }
        // It did not take the order, or took it otherwise.
        rest(p, 20000);
        if (answers(p, from) || answers(p, to)) return now == to;
        (void)p.speed(false);
        now = 0;
        ++lost;
        return false;
    }
    // At the start. A controller that a start before this one has left at the high speed is found there.
    template<class Port> bool search(Port &p)
    {
        if (!answers(p, slow) && !answers(p, fast)) { (void)p.speed(false); now = 0; return false; }
        found = now;
        return now == slow || change(p, slow) || now;
    }
    template<class Port> bool raise(Port &p)
    {
        if (now == fast) return true;
        if (now != slow) return false;
        if (change(p, fast)) { ++raised; return true; }
        ++refused;
        return false;
    }
    // After raise(), before the system has the controller: does the speed outlive a reset?
    template<class Port> bool settle(Port &p)
    {
        const uint8_t order[] = {1, 3, 0x0c, 0};
        if (now != fast) return now != 0;
        clear(p);
        if (!p.send(order, sizeof(order))) return false;
        const bool heard = hear(p, 0x0c03, 1000) == Complete;
        rest(p, 5000);
        if (alive(p)) { reset = Stays; return true; }
        if (!answers(p, slow)) { now = 0; ++lost; return false; }
        reset = heard ? FallsAfter : FallsBefore;
        (void)raise(p);
        return now != 0;
    }
    // The system has reset the controller, at NOW. Leaves the event for it in OUT, once the line is as fast as before.
    bool again() const { return now == fast && reset > Stays; }
    template<class Port> void renew(Port &p, uint8_t (&out)[7])
    {
        ++resets;
        status = 0;
        if (reset == FallsAfter) (void)hear(p, 0x0c03, 1000);
        const bool turned = p.speed(false);
        if (reset == FallsBefore && turned) (void)hear(p, 0x0c03, 1000);
        const uint8_t result = status;
        rest(p, 5000);
        now = slow;
        if (!alive(p) && !answers(p, fast) && !answers(p, slow)) { now = 0; ++lost; }
        (void)raise(p);
        const uint8_t event[] = {4, 0x0e, 4, 1, 3, 0x0c, result};
        for (unsigned i = 0; i < 7; ++i) out[i] = event[i];
    }
    // The system ends. Whatever starts next expects 115200.
    template<class Port> void lower(Port &p)
    {
        if (now == fast) (void)change(p, slow);
    }
};
} // namespace surface6
