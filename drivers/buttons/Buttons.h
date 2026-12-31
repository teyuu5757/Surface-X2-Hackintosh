// SPDX-License-Identifier: MIT
// The three buttons on the edge of the Surface: two for the volume, and power. What the power management chips say of them, and what the
// system is told.
//
//   left           pin 6 of the PMH0101 (chip 1, block 0x8d), low while it is pressed; pinctrl-spmi-gpio.c. [measured, 27.3-0.2.0]
//   power          "pwrkey" of the PMK8850 (chip 0, block 0x13), bit 7 of its state; pm8941-pwrkey.c, the third generation of that block.
//                  [measured, 27.3-0.2.0]
//   right          pin 5 of the PMH0104 with the number 11 on the second bus, like the left one. [measured, 27.3-0.2.3: of the 104 inputs of all
//                  chips it alone moved when the button was pressed.] The device tree of the same model (arewearmyet,
//                  mahua-microsoft-surface-pro-12th-edition.dts) has "resin", bit 6 beside the power button, but only because Qualcomm's own
//                  board is wired like that: on the Surface nothing in that register moves while the button is held [measured, 27.3-0.2.0].
//
// They are only looked at. Nothing is written to a chip, so holding the power button still switches the machine off by itself.
#pragma once
#include <stdint.h>

namespace surface6 {
enum Button : uint8_t { LeftButton = 1, RightButton = 2, PowerButton = 4 };

struct ButtonPages {
    static constexpr uint16_t power = 0x013, left = 0x18d, right = 0x2b8c;
    static constexpr unsigned kind = 0x00, state = 0x10, mode = 0x40;       // eight registers from each
    // type | subtype << 8 of all three; a pin's mode | its switch << 8, and its pull
    struct Pin { unsigned kind = 0, mode = 0, pull = 8; bool usable = false; } pins[2];      // left, right
    unsigned powerKind = 0;
    bool usable = false;

    // A pin (type 0x10) that is on, and an input: two bits in the subtypes from 0x10 on, three higher ones before.
    static bool input(unsigned kind, unsigned mode)
    {
        const unsigned way = (kind >> 8) >= 0x10 ? mode & 3 : mode >> 4 & 7;
        return (kind & 0xff) == 0x10 && (mode & 0x8000) && (way == 0 || way == 2);
    }
    static unsigned modeOf(const uint32_t (&how)[2]) { return (how[0] & 0xff) | (how[1] >> 16 & 0xff) << 8; }
    // From the registers 0 to 7 of the power button's block.
    void examine(const uint32_t (&block)[2])
    {
        powerKind = block[1] & 0xffff;
        // The state's bit 7 belongs to the third generation: subtypes 8 and 9.
        const unsigned generation = powerKind >> 8;
        usable = generation == 8 || generation == 9;
    }
    // A pin's registers 0 to 7 and 0x40 to 0x47, the left one's first.
    void examine(unsigned side, const uint32_t (&block)[2], const uint32_t (&how)[2])
    {
        auto &p = pins[side];
        p.kind = block[1] & 0xffff;
        p.mode = modeOf(how);
        p.pull = how[0] >> 16 & 7;
        // The right one is known by being set up like the left one. If it is not, nothing takes its place: a pin that is something else moves by
        // itself, and 27.3-0.2.2, which looked for another, turned the volume up without end.
        p.usable = input(p.kind, p.mode) && (!side || (pins[0].usable && p.pull == pins[0].pull));
    }
    // From the state of the three blocks.
    uint8_t pressed(unsigned power, unsigned leftPin, unsigned rightPin) const
    {
        return uint8_t((usable && power & 0x80 ? PowerButton : 0) | (pins[0].usable && !(leftPin & 1) ? LeftButton : 0) |
                       (pins[1].usable && !(rightPin & 1) ? RightButton : 0));
    }
};

// A button counts as pressed or released when it has been so for a while. One that is held while the system starts, or a line that never
// moves, counts only after it was released once.
struct Buttons {
    static constexpr unsigned settleMs = 20, quickMs = 10, idleMs = 40;
    unsigned since[3] = {}, presses[3] = {};        // left, right, power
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
    // After a sleep: what is held now, the press that woke the machine, counts only when it was let go of once.
    void afterSleep() { seen = held = ready = 0; begun = false; }
    // Until the next look: soon while anything is moving.
    unsigned rest(unsigned ms) const
    {
        for (unsigned i = 0; i < 3; ++i) if (((seen ^ held) >> i & 1 && ready >> i & 1) || held >> i & 1 || ms - since[i] < settleMs) return quickMs;
        return idleMs;
    }
};

// One byte: a bit for each button, the volume as a consumer control. The power button has its bit in any case, and a meaning only when given.
// The left button makes it louder and the right one quieter (the user's last word, 27.3-0.3.4; 27.3-0.2.1 to 27.3-0.3.3 had it the other way round).
static constexpr uint8_t buttonsDescriptor[] = {
    0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01,             // consumer page, consumer control, application
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x03, //   0 to 1, one bit, three of them
    0x09, 0xe9, 0x09, 0xea, 0x09, 0x30, 0x81, 0x02, //   volume increment, volume decrement, power: input
    0x95, 0x05, 0x81, 0x03,                         //   five bits without a meaning
    0xc0};
constexpr uint8_t buttonsReport(uint8_t held) { return held & (LeftButton | RightButton); }

// What the power button means, and a finger on the dark display. For macOS a power key among the keys of a keyboard only switches the display off and on
// [measured, 27.3-0.9.39], so it is told of the key for the light alone, and of sleep in the way that a power chip would take.
//
//   lit, a short press      sleep, when it is let go of. Only while sleep is switched on (debug.x1e_sleep_enable)
//   dark, a press           light, at once
//   dark, a finger lifted   light
//
// Whoever holds it wants the machine off, which the power chip does by itself: nothing happens here then.
struct PowerPress {
    enum Act : uint8_t { None, Light, Sleep };
    static constexpr unsigned shortMs = 1500;
    static constexpr unsigned darkMs = 700;         // the finger that was still on the display when it went out does not count
    unsigned downAt = 0, darkAt = 0, taps = 0, lights = 0, sleeps = 0;
    bool begun = false, down = false, counts = false, wasDark = false;

    Act look(bool held, bool dark, unsigned lifted, bool may, unsigned ms)
    {
        if (!begun) { begun = true; down = held; counts = false; wasDark = dark; darkAt = ms; taps = lifted; }
        if (dark && !wasDark) darkAt = ms;
        wasDark = dark;
        Act act = None;
        if (held && !down) {
            downAt = ms;
            counts = !dark;
            if (dark) act = Light;
        } else if (!held && down && counts && !dark && may && ms - downAt < shortMs) act = Sleep;
        down = held;
        if (lifted != taps && dark && ms - darkAt >= darkMs) act = Light;
        taps = lifted;
        lights += act == Light;
        sleeps += act == Sleep;
        return act;
    }
    void afterSleep() { begun = false; }
};

// The two volume buttons are on the upper edge in landscape, and the left one is the louder one (the user's wish, 27.3-0.3.4). Upside down it is still the
// one farther left, so they change places. In portrait it is the higher one: with the left edge up the upper edge is on the right and its left end on
// top, so they stay as they are, and with the right edge up they change. As in
// yzddmr6/onepluspad-2pro-macos (7e6ee045, ErhaiButtons/Buttons.h) a button that is held keeps its meaning, and so does one that joins it.
struct VolumeSides {
    static constexpr uint8_t both = LeftButton | RightButton;
    bool changed = false;
    uint8_t before = 0;
    // TURNED: () -> how the picture stands, in degrees clockwise. Only asked when a first button goes down.
    template<class Turned> uint8_t look(uint8_t held, Turned turned)
    {
        const uint8_t now = held & both;
        if (now && !before) { const unsigned degrees = turned(); changed = degrees == 180 || degrees == 270; }
        before = now;
        return changed && now && now != both ? held ^ both : held;
    }
};
} // namespace surface6
