// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// URS0 SuperSpeed port only. See xHCI 4.19.1.1.12 (host resume) and
// X1EUsbXhci, Leo Zhang, BSD-2-Clause-Patent. No USB2 resume or PHY writes.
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
