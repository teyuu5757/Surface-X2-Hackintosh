// SPDX-License-Identifier: MIT
// The three buttons on the edge of the Surface: volume up, volume down and power. What the power management chips say of them, and what the
// system is told.
//
// Where they are, read as specifications: the Surface's own table lists two lines for the volume buttons, up first (SSDT, device MSHW0040:
// 0x72 and 0x208 of PM01), and the device tree of the same model (arewearmyet, mahua-microsoft-surface-pro-12th-edition.dts) has them:
//   volume up      pin 6 of the PMH0101 (chip 1, block 0x8d), low while it is pressed; pinctrl-spmi-gpio.c
//   volume down    "resin" of the PMK8850 (chip 0, block 0x13), bit 6 of its state
//   power          "pwrkey" of the same block, bit 7; pm8941-pwrkey.c, the third generation of that block
// They are only looked at. Nothing is written to a chip, so holding the power button still switches the machine off by itself.
#pragma once
#include <stdint.h>

namespace surface6 {
enum Button : uint8_t { VolumeUp = 1, VolumeDown = 2, PowerButton = 4 };
// The power button is read and counted, and the system is not told of it: it would put the Surface to sleep, and nothing wakes it yet.
// To be set when sleep works.
static constexpr bool powerButtonGiven = false;

struct ButtonPages {
    static constexpr uint16_t power = 0x013, up = 0x18d;
    static constexpr unsigned kind = 0x00, state = 0x10, mode = 0x40;       // eight registers from each
    // type | subtype << 8, of both; the pin's mode | its switch << 8
    unsigned powerKind = 0, upKind = 0, upMode = 0;
    bool usable = false, upUsable = false;

    // From the registers 0 to 7 of both blocks and 0x40 to 0x47 of the pin.
    void examine(const uint32_t (&block)[2], const uint32_t (&pin)[2], const uint32_t (&how)[2])
    {
        powerKind = block[1] & 0xffff;
        upKind = pin[1] & 0xffff;
        upMode = (how[0] & 0xff) | (how[1] >> 16 & 0xff) << 8;
        // The state's bits 6 and 7 belong to the third generation: subtypes 8 and 9.
        const unsigned generation = powerKind >> 8;
        usable = generation == 8 || generation == 9;
        // A pin (type 0x10) that is on, and an input: two bits in the subtypes from 0x10 on, three higher ones before.
        const unsigned way = (upKind >> 8) >= 0x10 ? upMode & 3 : upMode >> 4 & 7;
        upUsable = (upKind & 0xff) == 0x10 && (upMode & 0x8000) && (way == 0 || way == 2);
    }
    uint8_t pressed(unsigned power, unsigned pin) const
    {
        return uint8_t((usable && power & 0x40 ? VolumeDown : 0) | (usable && power & 0x80 ? PowerButton : 0) | (upUsable && !(pin & 1) ? VolumeUp : 0));
    }
};

// A button counts as pressed or released when it has been so for a while. One that is held while the system starts, or a line that never
// moves, counts only after it was released once.
struct Buttons {
    static constexpr unsigned settleMs = 20, quickMs = 10, idleMs = 40;
    unsigned since[3] = {}, presses[3] = {};        // up, down, power
    uint8_t seen = 0, held = 0, ready = 0;
    bool begun = false;

    // VALID: the chips have answered. Without an answer nothing is held, so that no button stays down by a fault of the bus.
    uint8_t look(uint8_t now, bool valid, unsigned ms)
    {
        if (!valid) now = 0;
        for (unsigned i = 0; i < 3; ++i) {
            const uint8_t bit = uint8_t(1u << i);
            if (!begun || (now ^ seen) & bit) { since[i] = ms; continue; }
            if (ms - since[i] < settleMs) continue;
            if (!(now & bit)) { held &= uint8_t(~bit); if (valid) ready |= bit; }
            else if (ready & bit && !(held & bit)) { held |= bit; ++presses[i]; }
        }
        begun = true;
        seen = now;
        return held;
    }
    // Until the next look: soon while anything is moving.
    unsigned rest(unsigned ms) const
    {
        for (unsigned i = 0; i < 3; ++i) if (((seen ^ held) >> i & 1 && ready >> i & 1) || held >> i & 1 || ms - since[i] < settleMs) return quickMs;
        return idleMs;
    }
};

// One byte: a bit for each button, the volume as a consumer control. The power button has its bit in any case, and a meaning only when given.
static constexpr uint8_t buttonsDescriptor[] = {
    0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01,             // consumer page, consumer control, application
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x02, //   0 to 1, one bit, two of them
    0x09, 0xe9, 0x09, 0xea, 0x81, 0x02,             //   volume increment, volume decrement: input
    0x95, 0x06, 0x81, 0x03,                         //   six bits without a meaning
    0xc0};
static constexpr uint8_t buttonsDescriptorWithPower[] = {
    0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x03,
    0x09, 0xe9, 0x09, 0xea, 0x09, 0x30, 0x81, 0x02, //   and power
    0x95, 0x05, 0x81, 0x03,
    0xc0};
constexpr uint8_t buttonsReport(uint8_t held, bool withPower) { return held & (withPower ? 7 : 3); }
} // namespace surface6
