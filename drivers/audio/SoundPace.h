// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.18. How often the audio processor's thread looks (SurfaceAudio::loop), and the doorbell that the processor rings.
//
// Without sound it looked every 8 ms, 110 times a second. What comes then are the readings of two sensors, light 4 times a second and the accelerometer 10 times, and no one waits for them: the
// picture turns after the machine has been held differently for 600 ms (Posture.h). So every 100 ms is enough, as soon as nothing has been under way for a second. Whoever wants sound
// wakes the thread, as before.
//
// With sound it looks every millisecond, for a piece of 10 ms is done a hundred times a second. Level 2 (debug.surface_audio_pace, ../../platform/PaceSwitch.h) lets it sleep until the processor
// rings. All doorbells for these processors have one line, GIC_SPI 229 in glymur.dtsi (mailbox@3e04000), 261 and a level in the DSDT of a sister machine (a published sample, device IPCC). Without sound the line is not used: each
// reading would wake, and there are more of them than looks.
#pragma once
#include <stdint.h>
#include "../../platform/QuietPace.h"

namespace surface8 {
struct SoundPace {
    static constexpr unsigned soundMs = 1, before = 8, lineMs = 12;     // LINEMS: with the line relied on, should a ring get lost: four pieces, 40 ms, are always on their way
    surface6::QuietPace quiet{8, 8, 100, 1000, 1000};
    uint32_t level = 1, line = 0;                                       // the switch, and a PaceLine
    uint32_t looks = 0, rests = 0;                                      // RESTS: those that a ring may end
    // For how many ms. SOUND: some runs, or the start is not over. STIRS: the sensors are being asked, or a program reads them.
    unsigned rest(bool sound, bool stirs, unsigned now)
    {
        __atomic_store_n(&looks, looks + 1, __ATOMIC_RELAXED);
        const unsigned ms = quiet.rest(now, sound || stirs);
        return sound ? soundMs : __atomic_load_n(&level, __ATOMIC_ACQUIRE) ? ms : before;
    }
};

// The registers by which a processor takes a ring (Linux: qcom-ipcc.c, read as a specification; Guoguang's X1ECdspPas.h has the same for the X1E): who rings for what, or all ones; what may
// ring, what not, and a ring that was heard. A processor and its signal are one word. BOARD: get(Ipcc, at), set(Ipcc, at, value).
template<class Board> struct Doorbell {
    static constexpr uint32_t heard = 0x10, allow = 0x14, forbid = 0x18, clear = 0x1c, none = ~0u;
    Board &b;
    const uint32_t processor;                       // and its two signals: for messages, and for states
    const uint32_t signals[2];
    uint32_t strange = 0, stranger = none;          // rings that nobody here wants, and the last of them
    void open(bool on) { for (const uint32_t s : signals) b.set(Board::Ipcc, on ? allow : forbid, processor << 16 | s); }
    // Takes all that ring. True: one was ours, and they came to an end. Others are left from the machine's start, for no other driver here waits for a ring; they are switched off, or the line would stay on.
    bool take()
    {
        bool ours = false;
        for (unsigned i = 0; i < 64; ++i) {
            const uint32_t who = b.get(Board::Ipcc, heard);
            if (who == none) return ours;
            if (who == (processor << 16 | signals[0]) || who == (processor << 16 | signals[1])) ours = true;
            else { ++strange; stranger = who; b.set(Board::Ipcc, forbid, who); }
            b.set(Board::Ipcc, clear, who);
        }
        return false;
    }
};
} // namespace surface8
