// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.18. How often a USB host without an interrupt is looked at.
//
// macOS's part puts the transfers on the second interrupter, and only the first has a line to the processor: one per controller in glymur.dtsi ("dwc_usb3") and the same one in this machine's
// DSDT. So a thread looks. With something in a port it did so each millisecond, also when nothing came for minutes. [measured, 27.3-1.1.17, a dock with a keyboard, still picture] 1491 wakeups a
// second by the kernel, most of them for this.
//
// Now it is each millisecond until a second after the last thing that happened, then every 4, and every 8 from three seconds on. Two things end a quiet time. A device has something to say: that
// waits for the next look, 8 ms and the timer's slack (up to 1 ms) at most, and only the first time. Or macOS wants something of a device: then it rings the controller's doorbell, which
// SurfaceXHCI hears, and the thread is woken at once. An answer within a second waits no longer than before; one that takes a disk longer is found within half a percent of its own time. Sound
// and cameras never pause for a second. As long as no doorbell for a device has been heard, this is not relied on, and the looks stay at 1 ms.
#pragma once
#include "../../platform/QuietPace.h"

namespace surface6 {
// STIRS: something is on its way in a port, or the host reads as ones. TAKEN: devices, and their links stand.
enum class UsbPorts { Stirs, Taken, Empty };
template<class Regs> UsbPorts usbPorts(const Regs &regs, unsigned ports)
{
    constexpr unsigned connected = 1, reset = 1u << 4, changed = 1u << 17 | 1u << 21, u3 = 3;      // xHCI 5.4.8: CCS, PR, CSC and PRC, PLS
    if (!ports) return UsbPorts::Stirs;
    const unsigned at = ((regs[0] & 255) + 0x400) / 4;
    bool taken = false;
    for (unsigned i = 0; i < ports && i < 4; ++i) {
        const unsigned sc = regs[at + 4 * i];
        if (sc & (reset | changed) || (sc & connected && (sc >> 5 & 15) > u3)) return UsbPorts::Stirs;
        taken |= sc & connected;
    }
    return taken ? UsbPorts::Taken : UsbPorts::Empty;
}

struct UsbPace {
    // In ms. EARLY: the start is still going on, whose steps are counted in looks.
    static constexpr unsigned early = 30000, empty = 20;
    QuietPace pace{1, 4, 8, 1000, 3000};

    // By whoever rings, in any context.
    uint32_t bells = 0, trusted = 0, rests = 0;     // TRUSTED: one of them was for a device, and not for the controller itself. RESTS: the thread may be asleep for longer than 1 ms
    // By the thread alone; the switch only reads them.
    uint32_t looks = 0, deliveries = 0;
    uint32_t slow = 0, woken = 0;                   // rests of more than 1 ms with something in a port, and how many of them a doorbell has ended, or kept from beginning
    uint32_t late = 0;                              // looks that found something after such a rest that had run out: mostly a device that spoke first
    uint32_t longest = 0;                           // the longest that ran out, in us, whether something was found or not
    uint32_t seen = 0;
    bool taken = false, slept = false;

    // True: the thread has to be woken. SLOT and TARGET are both 0 for the controller's own commands.
    bool bell(unsigned slot, unsigned target)
    {
        if (slot | target) __atomic_store_n(&trusted, 1u, __ATOMIC_RELAXED);
        __atomic_add_fetch(&bells, 1u, __ATOMIC_SEQ_CST);
        return __atomic_load_n(&rests, __ATOMIC_SEQ_CST);
    }
    // After each look: how many ms until the next. CAME: a bit for each interrupter that had something. WAKES: a port is being woken, in steps that are counted in looks. ON: the switch.
    unsigned rest(UsbPorts ports, unsigned came, bool wakes, bool on, unsigned now)
    {
        const uint32_t rung = __atomic_load_n(&bells, __ATOMIC_SEQ_CST);
        count(looks);
        for (unsigned i = came; i; i &= i - 1) count(deliveries);
        if (came && slept) count(late);
        const unsigned ms = pace.rest(now, came || rung != seen || wakes || ports == UsbPorts::Stirs);
        seen = rung;
        taken = ports == UsbPorts::Taken;
        if (now < early || ports == UsbPorts::Stirs) return 1;
        if (ports == UsbPorts::Empty) return empty;
        return on && __atomic_load_n(&trusted, __ATOMIC_RELAXED) ? ms : 1;
    }
    // IO: pause() for 1 ms as ever; arm(MS), then cancel() or block(), which is true when the time ran out; us(). Who rings after REST has read the count is seen here, for the thread already
    // waits when it compares; who rings after that wakes it.
    template<class IO> void wait(IO &&io, unsigned ms)
    {
        slept = false;
        if (ms <= 1) return io.pause();
        const uint32_t from = io.us();
        __atomic_store_n(&rests, 1u, __ATOMIC_SEQ_CST);
        io.arm(ms);
        bool out = false;
        if (__atomic_load_n(&bells, __ATOMIC_SEQ_CST) != seen) io.cancel();
        else out = io.block();
        __atomic_store_n(&rests, 0u, __ATOMIC_SEQ_CST);
        if (!taken) return;
        count(slow);
        if (!out) return count(woken);
        slept = true;
        const uint32_t us = io.us() - from;
        if (us > longest) __atomic_store_n(&longest, us, __ATOMIC_RELAXED);
    }
private:
    static void count(uint32_t &n) { __atomic_store_n(&n, n + 1, __ATOMIC_RELAXED); }
};
} // namespace surface6
