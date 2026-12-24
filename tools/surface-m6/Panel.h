// SPDX-License-Identifier: MIT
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
    template<class Bus> bool change(Bus &bus, unsigned target)
    {
        if ((stage != Ready && stage != Published) || target < 20 || target > maxRaw) return false;
        if (target == level) return true;
        uint8_t read[3]{};
        if (!bus.read(0x721, read, bytes + 1) || read[0] != mode || decode(read + 1) != level) {
            stage = Verify;
            return false;
        }
        uint8_t b[2] = {uint8_t(bytes == 2 ? target >> 8 : target), uint8_t(target)};
        if (!bus.writeLevel(b, bytes) || !bus.read(0x722, read, bytes) || decode(read) != target) {
            stage = Verify;
            return false;
        }
        ++writes;
        level = target;
        return true;
    }
};
} // namespace surface6
