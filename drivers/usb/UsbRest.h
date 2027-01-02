// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.8. A USB controller with nothing in its socket rests. Linux has a rule of its own for this machine: a controller that does not rest keeps the supply of the
// whole chip (CX) at its higher point. Off after every start (debug.surface_usb_rest).
//
// Who stops the controller: we do, since 27.3-1.1.10. macOS's own driver knows four states (0 off, 1 system asleep, 2 suspended, 3 on) and goes to 2 by itself when nothing is plugged in;
// on a Mac its empty ports are at 2 or 0 for 99 % of the time (read with ioreg, macOS 27.2). Ours wishes for 3 by itself. So its two wishes go
// down to 2 and up again (UsbWishes.h), and nothing else of macOS's is used for that: its setPowerFloor() is a lock, and 27.3-1.1.8 to 1.1.22 never gave it back.
//
// At 2 it does not halt the controller, as was believed here until 27.3-1.1.9, which then gave up with TURNS [measured]. Read in macOS 27.3's driver: on the way to 2 it only switches seven of
// its eight event rings off, on the way back to 3 it switches them on, and it looks at neither run nor halted for that; it halts the controller on the way to 1 alone, when the
// system sleeps. What makes state 2 save something on a Mac is in Apple's drivers for its own chips. So here the run bit is taken away behind it, and given back before it is told to go
// to 3. xHCI allows that at any time and keeps what it has (5.4.1, 4.6.1); Linux halts an idle controller too. An order to a halted controller is refused by macOS's driver by itself.
// Then the two PHYs are told that they may sleep, and the clocks inside that they may stop, which is what Linux does, and the thread that looks for the controller's events has nothing to do
// (patch 0059, BSD-2-Clause-Patent). The way back is the other way round. The run bit comes right behind the PHYs, so that a plug is seen by a controller that runs, and is reported.
//
// Who says that something is plugged in: not the controller, for it stands. The processor that knows the plugs does (drivers/usb4/PlugLink.h), which has nothing to do with it;
// SurfaceUSB4.cpp asks it twenty times a second and leaves the answer in Shared.h (PLUGS), with the time. No answer, or an old one, counts as plugged in.
//
// What is not touched: clocks, power domains, the fast PHY's own registers. That the clocks go too would need a promise that nobody reads the controller meanwhile, and macOS's
// driver has it mapped.
//
// The registers are Synopsys' and the same in every DWC3 (upstream's X1EBoardPower.h): 0xc110 bit 0 keeps the clocks inside running, 0xc200 bits 6 and 8 are the USB 2 PHY's sleep,
// 0xc2c0 bit 17 the USB 3 PHY's. The controllers are at 0xa600000 and 0xa800000 (glymur.dtsi).
#pragma once
#include <stdint.h>

namespace surface6 {
struct UsbWhy {
    // BUSY: something is plugged in, has just been, or the system goes to sleep: no fault, it is tried again later. PHY: not as it has to be. STAYS: macOS's driver did not go to 2.
    // TURNS: it did, but the controller did not halt. KEPT: a PHY did not take the word. NOTE: the word could not be written to the disk. DEAD: the controller did not begin again.
    enum : unsigned { Fine, Power, Kind, Busy, Phy, Stays, Turns, Kept, Note, Dead };
};
// IO: get(at), set(at, value) in the controller; powered(), its supply and its clock are there; wish(state), the state that macOS's driver wishes for, which waits for nothing, 0 if it was told;
// state(), the one it is in; going(), the one that it has been told to go to last, which is said before macOS's driver does anything for it; hold(on), nobody is
// told to go anywhere meanwhile; mark(step), true once the word is on the disk, before what the step does; saw(), it is at 2 or will not get there: who wants what
// is to be kept for the journal now; pause(ms).
template<class IO> struct UsbRest {
    using Why = UsbWhy;
    static constexpr unsigned core = 0xc110, id = 0xc120, phy2 = 0xc200, phy3 = 0xc2c0;
    static constexpr unsigned awake = 1, sleep2 = 1u << 6 | 1u << 8, sleep3 = 1u << 17, reset = 1u << 31, host = 0x1000, mode = 0x3800;
    static constexpr unsigned run = 1, orders = 1u << 1 | 1u << 8 | 1u << 9, halted = 1, connected = 1, changed = 1u << 17, on = 3, suspended = 2;
    enum Step : unsigned { Look, Lower, Halt, Phys, Wake, Done, Steps };
    IO &io;
    unsigned keptCore = 0, kept2 = 0, kept3 = 0, tookMs = 0;
    bool rests = false, slept = false, stopped = false;         // SLEPT: the PHYs have been told; STOPPED: the run bit has been taken away by us
    bool ours = false;
    unsigned early = 0;                         // a port had something to say before the controller ran again: whether that is reported is not known
    explicit UsbRest(IO &i) : io(i) {}

    unsigned op(unsigned at) { return (io.get(0) & 255) + at; }
    bool runs() { const unsigned c = io.get(op(0)), s = io.get(op(4)); return c != ~0u && c & run && !(s & halted); }
    bool stands() { const unsigned c = io.get(op(0)), s = io.get(op(4)); return c != ~0u && !(c & run) && s & halted; }
    // The run bit alone. ORDERS: reset, save and restore, which are never to be written back. It may only be set when the controller has halted.
    bool turn(bool go)
    {
        for (unsigned i = 0; go && i < 100 && !(io.get(op(4)) & halted); ++i) io.pause(1);
        // Taken only while macOS's driver is at 2 and stays there, given back only if it is not on its way down, where it has the bit for itself. What it is told next waits that long.
        io.hold(true);
        const unsigned c = io.get(op(0));
        const bool may = c != ~0u && (go ? io.going() >= suspended && io.get(op(4)) & halted : io.going() == suspended && io.state() == suspended && !used());
        if (may) {
            if (!go) stopped = true;
            io.set(op(0), (c & ~(orders | run)) | (go ? run : 0));
        }
        io.hold(false);
        if (!may) return false;
        for (unsigned i = 0; i < 100; ++i) {
            if (go ? runs() : stands()) return true;
            io.pause(1);
        }
        return false;
    }
    bool used()
    {
        const unsigned ports = io.get(4) >> 24;
        for (unsigned i = 0; i < ports && i < 8; ++i) if (io.get(op(0x400 + 16 * i)) & (connected | changed)) return true;
        return false;
    }
    // The state that counts: macOS's driver may begin to start the controller by itself, and says 3 only when that has gone well, for which it needs the events that nobody delivers
    // while the controller rests.
    // UP() that ended with it running at 2 has set it running itself: then 2 is what it is.
    unsigned level() { const unsigned is = io.state(); return is == suspended && rests && !ours && runs() ? on : is; }
    // Reads only.
    unsigned look()
    {
        if (!io.powered()) return Why::Power;
        const unsigned ip = io.get(id) >> 16, ports = io.get(4) >> 24, is = io.get(core);
        if ((ip != 0x3331 && ip != 0x3332) || !ports || ports > 8 || (is & mode) != host) return Why::Kind;
        if (!runs() || io.state() != on || used()) return Why::Busy;
        keptCore = is;
        kept2 = io.get(phy2);
        kept3 = io.get(phy3);
        return !kept2 || !kept3 || (kept2 | kept3) & reset ? Why::Phy : Why::Fine;
    }
    // Behind a look() that was fine. Not 0: it is on again, or up() has to be asked once more (RESTS).
    unsigned down()
    {
        if (!io.mark(Lower)) return Why::Note;
        rests = true;
        ours = stopped = false;
        unsigned why = io.wish(suspended) ? unsigned(Why::Stays) : 0;
        for (unsigned i = 0; !why && io.state() != suspended; ++i) {
            if (io.state() < suspended || used()) why = Why::Busy;
            else if (i == 300) why = Why::Stays;
            else io.pause(10);
        }
        io.saw();
        if (!why && !stands()) {
            if (!io.mark(Halt)) why = Why::Note;
            else if (!turn(false)) why = stopped ? Why::Turns : Why::Busy;       // the word took its time
        }
        if (!why && !io.mark(Phys)) why = Why::Note;
        // The word took its time.
        if (!why && !(io.going() == suspended && io.state() == suspended && stands() && !used())) why = Why::Busy;
        if (!why) {
            slept = true;
            io.set(core, keptCore & ~awake);
            io.set(phy2, kept2 | sleep2);
            io.set(phy3, kept3 | sleep3);
            if (io.get(core) & awake || (io.get(phy2) & sleep2) != sleep2 || !(io.get(phy3) & sleep3)) why = Why::Kept;
        }
        if (why) (void)up();
        return why;
    }
    unsigned up()
    {
        (void)io.mark(Wake);
        for (unsigned i = 0; slept && i < 3; ++i) {
            io.set(phy3, kept3);
            io.set(phy2, kept2);
            io.set(core, keptCore);
            slept = io.get(phy3) != kept3 || io.get(phy2) != kept2 || io.get(core) != keptCore;
        }
        // With the system asleep macOS's driver starts it when that wakes.
        if (stopped && io.state() >= suspended && !runs()) {
            early += used();
            (void)turn(true);
        }
        stopped = stopped && io.state() >= suspended && !runs();
        io.pause(1);
        (void)io.wish(on);
        for (tookMs = 0; tookMs < 1500; tookMs += 5) {
            // With the system asleep it is told where to go when that wakes, and goes there then.
            if (io.state() < suspended || (io.state() == on && runs())) { rests = false; (void)io.mark(Done); return Why::Fine; }
            io.pause(5);
        }
        ours = runs();
        return Why::Dead;
    }
};

// What Shared.h has of a socket, one byte each: KNOWN, the processor has answered for it; THERE, something is in it; TAKEN, a router or a picture has its PHY.
struct UsbPlug { enum : unsigned { Known = 1, There = 2, Taken = 4 }; static constexpr bool empty(unsigned v) { return (v & 7) == Known; } };

// When. The first rest of a start is a trial of ten seconds: then the controller has to run again. One that does not is asked again each second, and there is no more rest in this start.
struct UsbRule {
    enum Do : unsigned { Nothing, Down, Up };
    static constexpr unsigned before = 10000, trial = 10000, pause = 1000, most = 20, old = 1500, early = 60000;     // milliseconds
    bool wanted = false, rests = false, proven = false, failed = false, empty = false, dead = false;
    unsigned since = 0, tries = 0, looked = 0;          // SINCE the last change of any of these

    // PLUG with the time at which it was said; STATE: of macOS's driver. Below 2 the system sleeps or goes down: nobody is disturbed then.
    Do next(unsigned plug, unsigned at, unsigned state, unsigned now)
    {
        const bool is = UsbPlug::empty(plug) && int(now - at) < int(old);      // it may have been said a moment after NOW was read
        if (is != empty) { empty = is; looked = 0; if (!rests) since = now; }
        const unsigned for_ = now - since;
        if (state < 2) {
            if (!rests && !dead) { since = now; looked = 0; }
            return Nothing;
        }
        if (dead) return for_ >= pause && (tries < most || state == 3) ? Up : Nothing;      // also after the last try, if it has come by itself
        if (rests) return !empty || !wanted || state != 2 || (!proven && for_ >= trial) ? Up : Nothing;
        return wanted && !failed && empty && now >= early && looked < 5 && for_ >= before ? Down : Nothing;
    }
    // How long until the next look, in milliseconds. 27.3-1.1.14: not twenty times a second for ever. With a controller at rest a plug is seen within 150 ms, for the processor of the plugs is
    // asked every 50; with something in the socket nothing is waited for.
    unsigned pace() const { return dead ? 50 : rests ? 100 : empty && wanted && !failed ? 250 : 500; }
    void later(unsigned now) { since = now; ++looked; }
    // BACK: it did not go to rest, and is on again.
    void went(unsigned why, bool back, unsigned now)
    {
        if (why == UsbWhy::Busy && back) return later(now);
        since = now;
        rests = !why;
        failed |= why != 0;
        dead = why && !back;
    }
    void came(unsigned why, unsigned from, unsigned now)
    {
        if (why) { dead = failed = true; ++tries; }
        else { if (rests && !dead && from - since >= trial) proven = true; rests = dead = false; tries = 0; }
        since = now;
    }
};
} // namespace surface6
