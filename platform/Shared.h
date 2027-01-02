// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.0.4. What the CPU's and the GPU's clocks depend on and another driver
// knows. SurfacePlatform.cpp keeps it, for as long as the system runs; each word
// has one writer, and nobody waits for one. 0 in POWERAT: no battery reading yet.
#pragma once
#include <stdint.h>
#include "RailVotes.h"
#include "ScreenShare.h"

namespace surface6 {
// 27.3-0.1.5. The SMMU of the PCIe ports has one queue for its commands. The internal disk and the Wi-Fi card each get an entry of their own
// in its stream table through it, and one of them is at it at a time: it holds the turn. The one after it cannot go by the loader's record
// of the queue and the table any more, so the turn says where the queue was left and which branches of the table are ours.
//
// The disk goes first, for the system may one day start from it, and the card's firmware is read from a disk. EXPECTED says that it is
// still to come. The card waits for that, but only for a while.
struct SmmuTurn {
    enum Who : unsigned { Disk, Card, Tunnel, Count };      // TUNNEL: a disk behind USB4 (drivers/usb4), later than both
    static constexpr unsigned known = 1u << 31;
    unsigned held;
    unsigned expected;
    unsigned left;                  // the place in the queue, with KNOWN; 0 before anybody was there
    uint64_t branch[Count];

    bool take()
    {
        unsigned none = 0;
        return __atomic_compare_exchange_n(&held, &none, 1u, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
    }
    void give(unsigned who, uint64_t at, unsigned place)
    {
        branch[who] = at;
        left = place | known;
        __atomic_store_n(&held, 0u, __ATOMIC_RELEASE);
    }
};
struct Shared {
    unsigned frames;            // shown by the display (SurfaceDisplay.cpp)
    unsigned external;          // on external power; the rest from the battery (SurfaceSAM.cpp)
    unsigned percent;
    unsigned drain;             // mW out of the battery, 0 while it is charged or idle
    unsigned powerAt;           // when that was read, in milliseconds of uptime
    SmmuTurn smmu;
    unsigned alone;             // 27.3-0.1.9: one driver at a time at the box for power votes and at the free entries of the other SMMU (HardBoard.h)
    unsigned disk;              // 27.3-0.2.8: requests that the internal disk was asked for (SurfaceNVMe.cpp, several threads)
    unsigned secure;            // 27.3-0.3.2: one driver at a time asks the secure world (SecureCall.h)
    RailWishes rails;           // 27.3-0.9.32: who wants how much of the supplies that several need; with ALONE

    // Who is on the air at 2.4 GHz besides Bluetooth: X1EWifi.cpp writes it, BluetoothDriver.h looks at it.
    enum Air : unsigned { AirDrop = 1, Network = 2 };
    unsigned air;
    // 27.3-0.9.40. The display is out (SurfaceDisplay.cpp), and how many fingers have been lifted from it (TouchDriver.h). SurfaceButtons.cpp looks.
    unsigned dark, taps;
    unsigned always;            // 27.3-0.9.54: one driver at a time writes to the always-on processor (Aoss.h)
    ScreenShare screen;         // 27.3-0.10.2: the external display
    unsigned seldom;            // 27.3-1.1.5: the journal's first file is full, and lines that come again and again are wanted less often (SurfaceJournal.cpp, diagnostics/Thin.h)
    // 27.3-1.1.8, the rest of an empty USB controller (drivers/usb/UsbRest.h). PLUGS: what the processor of the plugs says of each socket, a byte each (UsbPlug), and PLUGSAT when,
    // in milliseconds (SurfaceUSB4.cpp); USBTAKEN: who has a socket's PHY has said so (Usb4Trial.h); USBRESTS: a bit for each controller that rests or is about to (UsbRestDriver.h).
    unsigned plugs, plugsAt, usbTaken[2], usbRests;
    unsigned wantedMode;        // 27.3-1.0.21: a Mode, as somebody has asked for it (ModeSwitch.h). Zero at every start
    // 27.3-1.1.10: lines of the devices' journal that wait for the next beat (diagnostics/Beat.h), for the kernel's last words. LINES stays where it is.
    const char *lines;
    unsigned lineBytes;
    unsigned inputAt, calm;     // 27.3-1.1.11: when somebody has touched the display or moved the pointer last, in milliseconds of uptime (InputSign.h); the processors have been lowered (SurfaceCPU.cpp)
    const void *diskSleeps;     // 27.3-1.1.14: while the internal disk may be in its deep rest, whom to wake when somebody touches the machine (SurfaceNVMe.cpp, InputSign.h). Else null
    unsigned gpuAt;             // 27.3-1.1.20: how many are just now at a register of the GPU that may be without power (GpuDriver.h, Touch). Who gets no answer stays there
    unsigned crashes;           // and how many crashes the disk's driver has kept, times 256, with the kind of the last one: 1, or 2 if GPUAT was not 0 then (SurfaceNVMe.cpp, LastWords.h)
    unsigned radioBeat;         // 27.3-1.2.3: when the Wi-Fi driver's thread came by last, in milliseconds of uptime; 0: not yet. If it stands still, the journal says so (SurfaceJournal.cpp)
    unsigned litAt;             // 27.3-1.1.8: when the display began to come on last, in milliseconds of uptime, before its first picture (SurfaceDisplay.cpp). X1EWifi.cpp looks

    // 27.3-1.1.21, both for a machine that sleeps. BATTERYHOLD: what keeps it awake until somebody looks after the battery (SleepHold.h; SurfaceOff.cpp makes it, SurfaceSAM.cpp lets go of it). NAP: asked at each
    // look for the power button, twenty times a second with the interrupts off; one of the kernel's reasons to wake (X1E_WAKE_, osfmk/arm64/x1e_s2idle.h), or 0. SurfaceSAM.cpp sets it, SurfaceButtons.cpp asks.
    uint64_t batteryHold;
    int (*nap)();

    static unsigned read(const unsigned &v) { return __atomic_load_n(&v, __ATOMIC_ACQUIRE); }
    static void store(unsigned &v, unsigned to) { __atomic_store_n(&v, to, __ATOMIC_RELEASE); }
    // 27.3-1.0.21. How the machine is to run. BALANCED is what it did before there were modes, in every point. The drivers ask for it at their usual rounds, through MODE() alone.
    enum Mode : unsigned { Balanced, Saver, Performance, Modes };
    // What counts now: PERFORMANCE only while there is external power, at once and by itself, and again when it is back. Without the platform's driver: balanced.
    static unsigned mode(const Shared *s)
    {
        const unsigned wanted = s ? read(s->wantedMode) : unsigned(Balanced);
        if (wanted == Performance) return read(s->external) ? Performance : Balanced;
        return wanted == Saver ? Saver : Balanced;
    }
    void power(bool ac, unsigned pct, unsigned mw, unsigned now)
    {
        store(external, ac);
        store(percent, pct);
        store(drain, mw);
        store(powerAt, now ? now : 1);
    }
};

// How much power may be used. On external power everything; on the battery less,
// less again when it is nearly empty, and STEPS less while more than BUDGET
// flows out of it. The limits are ours, for a tablet with a battery of about 50 Wh.
//
// 27.3-0.0.5: switched off by the user's decision, who wants the same speed on the
// battery. SUPPLY still says for the journal what the machine runs on. The limits
// by temperature are not part of this. To have them back: LIMITS, true.
struct PowerLimit {
    enum Mode : unsigned { Mains, Battery, Low };
    static constexpr unsigned low = 20, budget = 30000, relaxed = 24000, mostSteps = 6;
    static constexpr bool limits = false;
    bool limited = limits;
    unsigned mode = Mains, supply = Mains, steps = 0, seen = 0;
    void look(const Shared *s)
    {
        const unsigned at = s ? Shared::read(s->powerAt) : 0;
        if (!at || at == seen) return;
        seen = at;
        const unsigned drain = Shared::read(s->drain);
        supply = Shared::read(s->external) ? Mains : Shared::read(s->percent) <= low ? Low : Battery;
        mode = limited ? supply : Mains;
        if (mode == Mains) steps = 0;
        else if (drain > budget) { if (steps < mostSteps) ++steps; }
        else if (drain < relaxed && steps) --steps;
    }
};
} // namespace surface6
