// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The arbiter's registers for PmicRead.h, in the kernel. Only the channels can be written, for the read commands.
#pragma once
#include <IOKit/IOLib.h>
#include "PmicRead.h"
#include "Window.h"

namespace surface6 {
struct PmicBus {
    Window registers, table, channels;
    bool open()
    {
        using P = PmicRead<PmicBus, 1>;
        return registers.open(P::coreAt, P::coreSize) && table.open(P::mapAt, P::mapSize) && channels.open(P::channelsAt, P::channelsSize, true);
    }
    void close() { channels.close(); table.close(); registers.close(); }
    unsigned core(unsigned at) const { return registers.get(at); }
    unsigned map(unsigned at) const { return table.get(at); }
    unsigned channel(unsigned at) const { return channels.get(at); }
    void channel(unsigned at, unsigned v) { channels.set(at, v); }
    static void pause(unsigned us) { IODelay(us); }
};
} // namespace surface6
