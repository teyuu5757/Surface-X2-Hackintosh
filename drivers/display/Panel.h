// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Surface OLED eDP policy. Values are DPCD register values, not measured nits.
#pragma once
#include <stdint.h>
namespace surface6 {
enum PanelStage : unsigned {
    NoPanel, ClockMap, ClockOff, AuxMap, AuxBusy, Caps, Mode, Width, Level, Ready, Verify, Published
};
struct Panel {
    unsigned stage = NoPanel, bytes = 0, maxRaw = 0, level = 0, writes = 0;
    unsigned caps = 0, mode = 0, depth = 0;
    unsigned good = Ready, faults = 0;       // the stage without a fault, and how many there were
    bool accept(const uint8_t *cap, const uint8_t *cfg)
    {
        stage = Caps;
        caps = cap[1] | (unsigned(cap[2]) << 8);
        mode = cfg[1]; depth = cfg[4] & 31;
        if (cap[0] > 6 || !(cap[1] & 1) || !(cap[2] & 2)) return false;
        stage = Mode;
        // Never change the panel's power, PWM, link training or control mode.
        if ((mode & 3) != 2 || (mode & 0x60)) return false;
        stage = Width;
        bytes = cap[2] & 4 ? 2 : 1;
        if (bytes == 2 && (depth < 8 || depth > 16)) return false;
        maxRaw = bytes == 2 ? (1u << depth) - 1 : 255;
        stage = Level;
        level = decode(cfg + 2);
        if (!level || level > maxRaw) return false;
        stage = Ready;
        return true;
    }
    unsigned decode(const uint8_t *b) const { return bytes == 2 ? (unsigned(b[0]) << 8) | b[1] : b[0]; }
    // TARGET: 0 puts the panel out, 20 and more are levels. Whatever goes wrong counts for this time alone: the next request looks at the panel
    // anew. Until 27.3-0.1.14 one answer that was not as expected ended all changes until the next start.
    template<class Bus> bool change(Bus &bus, unsigned target)
    {
        if ((stage != Ready && stage != Published && stage != Verify) || (target && target < 20) || target > maxRaw) return false;
        if (stage != Verify) {
            if (target == level) return true;
            good = stage;
        }
        stage = Verify;
        uint8_t read[3]{};
        // Another mode of control is not ours to change.
        if (!bus.read(0x721, read, bytes + 1) || read[0] != mode) { ++faults; return false; }
        level = decode(read + 1);           // whoever has set it
        if (level != target) {
            uint8_t b[2] = {uint8_t(bytes == 2 ? target >> 8 : target), uint8_t(target)};
            if (!bus.writeLevel(b, bytes) || !bus.read(0x722, read, bytes)) { ++faults; return false; }
            level = decode(read);
            if (level != target) { ++faults; return false; }
            ++writes;
        }
        stage = good;
        return true;
    }
};
} // namespace surface6
