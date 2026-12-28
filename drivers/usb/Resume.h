// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// URS0 SuperSpeed port only. See xHCI 4.19.1.1.12 (host resume) and
// X1EUsbXhci, Leo Zhang, BSD-2-Clause-Patent.
struct M5Resume {
    static constexpr unsigned command = 0x30, status = 0x34, port = 0x440;
    static constexpr unsigned limit = 24000, maxAttempts = 8;
    unsigned polls = 0, consecutive = 0, next = 0;
    bool awaiting = false;
    // Only the poller updates counters. The sysctl reader copies them atomically.
    unsigned attempts = 0, resumed = 0, states = 0;
    static bool running(unsigned cmd, unsigned sts)
    {
        // Run, no controller reset/save/restore and no host or save errors.
        return (cmd & 0x383) == 1 && !(sts & 0x1f05);
    }
    static bool suspended(unsigned sc)
    {
        // v3.4: connected, enabled, powered, speed ID 5, U3. Wake enables
        // and a link change may vary. Reject disconnect/reset/other changes.
        return (sc & ~0x0e400000u) == 0x1663;
    }
    template<class Host> void poll(Host &io)
    {
        if (polls >= limit) return;
        ++polls;
        unsigned sc = io.read(port);
        unsigned pls = (sc >> 5) & 15;
        __atomic_fetch_or(&states, 1u << pls, __ATOMIC_RELAXED);
        if (!running(io.read(command),io.read(status)) || (sc & 0x3e1f) != 0x1603) {
            consecutive = 0;
            awaiting = false;
            return;
        }
        if (awaiting && pls == 0) {
            __atomic_add_fetch(&resumed, 1u, __ATOMIC_RELAXED);
            awaiting = false;
        }
        if (!suspended(sc) || polls < next || __atomic_load_n(&attempts,__ATOMIC_RELAXED) >= maxAttempts) {
            consecutive = 0;
            return;
        }
        if (++consecutive < 5) return;
        consecutive = 0;
        if (!io.owned() || !running(io.read(command),io.read(status)) || io.read(port) != sc) return;
        // Preserve power and wake enables only. Never echo PED, resets or
        // write-one-to-clear change flags. LWS requests U0 on a USB3 port.
        io.write(port, (sc & 0x0e000200u) | (1u << 16));
        __atomic_add_fetch(&attempts, 1u, __ATOMIC_RELAXED);
        awaiting = true;
        next = polls + 250;
    }
};

// URS1 bus 2, root port 1, one external hub. Keep separate masks for
// boot keyboard and mouse interfaces. One composite mouse can expose both.
static inline unsigned m5_input_port(unsigned location, unsigned usage, unsigned protocol)
{
    if ((location & 0xfff0ffffu) != 0x02100000u) return 0;
    const unsigned port = (location >> 16) & 15u;
    if (!port) return 0;
    if (usage == 6 && protocol == 1) return 1u << port;
    if (usage == 2 && protocol == 2) return 1u << (port + 16);
    return 0;
}

static inline bool m5_input_pair(unsigned seen)
{
    const unsigned keys = seen & 0xffff, mice = seen >> 16, ports = keys | mice;
    return keys && mice && (ports & (ports - 1));
}

// URS1's measured high-speed USB2 port. Adapted from X1EUsbXhci
// (Leo Zhang, BSD-2-Clause-Patent) with monotonic timing per xHCI 4.15.2.2.
struct M5USB2Resume {
    static constexpr unsigned port = 0x430;
    static constexpr unsigned preserve = 0x0e000200u; // wake enables and Port Power
    static constexpr unsigned linkMask = 15u << 5, linkStrobe = 1u << 16;
    static constexpr unsigned highSpeed = 0x0e03, linkChange = 1u << 22;
    static constexpr unsigned enableChange = 1u << 18;
    static constexpr unsigned u0 = 0, u3 = 3, resume = 15;
    static constexpr uint64_t ms = 1000000;
    static constexpr unsigned maxAttempts = 3;

    enum class Phase { Observing, Signaling, AwaitingU0, Done };
    Phase phase = Phase::Observing;
    unsigned consecutive = 0;
    unsigned attempts = 0, resumed = 0, states = 0;
    uint64_t observeUntil = 0, transitionAt = 0, retryAt = 0;
    unsigned emptySamples = 0;
    uint64_t sampleAt = 0;

    static bool connected(unsigned sc)
    {
        return (sc & ~(0x0e000000u | linkChange | linkMask)) == highSpeed;
    }

    // PEC latches a prior disable (xHCI 4.19.2). On this Surface the
    // recovery sample has PEC+PLC set, yet the link is enabled and in U0.
    // Accept that as a read-only observation. Never relax the write guard.
    static bool active(unsigned sc)
    {
        return !(sc & linkMask) && connected(sc & ~enableChange);
    }

    // Called on the root device's enumeration thread, never the IRQ poller.
    // Allow USB 2.0 TRSMRCY after resume before the first descriptor request.
    template<class Host, class Sleep> static bool settle(Host &io, Sleep sleep)
    {
        const uint64_t start = io.now();
        uint64_t ready = 0;
        for (unsigned i = 0; i < 100; ++i) {
            const unsigned sc = io.read(port);
            const uint64_t now = io.now();
            if (now - start >= 100 * ms || !io.owned() ||
                !M5Resume::running(io.read(M5Resume::command), io.read(M5Resume::status)) ||
                !(sc & 1u) || (sc & 0x18u)) return false;
            if (active(sc)) {
                if (!ready) ready = now + 10 * ms;
                if (now >= ready) return true;
            } else ready = 0;
            sleep();
        }
        return false;
    }

    template<class Host> static bool request(Host &io, unsigned sc, unsigned link)
    {
        if (!io.owned() || (link == resume && io.enumerated()) ||
            !M5Resume::running(io.read(M5Resume::command),io.read(M5Resume::status)) ||
            io.read(port) != sc) return false;
        io.write(port, (sc & preserve) | linkStrobe | (link << 5));
        return true;
    }

    // Allow a new attempt without restarting the desktop. A failed or idle
    // link cannot reset the budget. Require two powered, disconnected RxDetect
    // samples, followed by an enabled high-speed device on this same port.
    template<class Host> void watchAttach(Host &io)
    {
        const uint64_t now = io.now();
        if (phase != Phase::Done || now < sampleAt) return;
        sampleAt = now + 50 * ms;
        if (!M5Resume::running(io.read(M5Resume::command), io.read(M5Resume::status))) {
            emptySamples = 0;
            return;
        }
        const unsigned sc = io.read(port);
        if (emptySamples < 2) {
            if ((sc & ~(0x0e000000u | linkChange)) != 0x2a0u) emptySamples = 0;
            else if (++emptySamples == 2) io.clearInputs();
            return;
        }
        if (!connected(sc) || !io.owned() || io.enumerated()) return;
        emptySamples = consecutive = 0;
        retryAt = transitionAt = 0;
        __atomic_store_n(&attempts, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&resumed, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&states, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&observeUntil, now + 10000 * ms, __ATOMIC_RELEASE);
        phase = Phase::Observing;
    }

    template<class Host> void poll(Host &io)
    {
        if (phase == Phase::Done) return;
        const unsigned sc = io.read(port);
        const unsigned link = (sc & linkMask) >> 5;
        const uint64_t now = io.now();
        const bool running = M5Resume::running(io.read(M5Resume::command),io.read(M5Resume::status));
        __atomic_fetch_or(&states, 1u << link, __ATOMIC_RELAXED);
        uint64_t until = __atomic_load_n(&observeUntil, __ATOMIC_RELAXED);
        if (running && !until) {
            until = now + 10000 * ms;
            __atomic_store_n(&observeUntil, until, __ATOMIC_RELEASE);
        }
        if (phase == Phase::Observing && ((until && now >= until) || io.enumerated() ||
            __atomic_load_n(&attempts,__ATOMIC_RELAXED) >= maxAttempts)) {
            phase = Phase::Done;
            return;
        }
        if (phase != Phase::Observing && running && active(sc)) {
            if (!io.owned()) {
                phase = Phase::Done;
                return;
            }
            __atomic_add_fetch(&resumed, 1u, __ATOMIC_RELAXED);
            phase = Phase::Observing;
            retryAt = now + 250 * ms;
            return;
        }
        if (!connected(sc) || !running) {
            consecutive = 0;
            if (phase != Phase::Observing) phase = Phase::Done;
            return;
        }
        if (phase == Phase::Signaling) {
            if (now < transitionAt) return;
            if (link == resume && request(io, sc, u0)) {
                phase = Phase::AwaitingU0;
                transitionAt = io.now() + 50 * ms;
            } else if (link != resume || now >= transitionAt + 50 * ms) {
                phase = Phase::Observing;
                retryAt = now + 250 * ms;
            }
            return;
        }
        if (phase == Phase::AwaitingU0) {
            if (now >= transitionAt) {
                phase = Phase::Observing;
                retryAt = now + 250 * ms;
            }
            return;
        }

        if (link != u3 || now < retryAt) {
            consecutive = 0;
            return;
        }
        if (++consecutive < 5) return;
        consecutive = 0;
        if (request(io, sc, resume)) {
            __atomic_add_fetch(&attempts, 1u, __ATOMIC_RELAXED);
            phase = Phase::Signaling;
            transitionAt = io.now() + 20 * ms;
        }
    }
};
