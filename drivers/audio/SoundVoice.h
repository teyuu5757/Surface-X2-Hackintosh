// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.2.0. The values of the speakers' sound (hal/Voice.h) on their way from root, or from a file, to the sound plug-in. One line of whole numbers:
//
//   1 PARTS  WAY WAY  TRIM TRIM  LOW MIDDLE HIGH  OLD  N  and N times  SIDES KIND HZ Q DB
//
//   PARTS   what works: 1 these values (and then the bands always), 2 the limiter in bands, 4 rounding with dither, 8 the correction of second harmonics in the speaker block;
//           16 alone: the old sound turned down by OLD, to compare the two at the same loudness
//   WAY     left, right: 1, or -1 if that side is turned
//   TRIM    left, right: hundredths of a dB, -600 to 0
//   LOW..   what each band may have of full scale, in thousandths: 100 to 500, and 200 to 944
//   OLD     hundredths of a dB, -600 to 0
//   SIDES   1 left, 2 right, 3 both.  KIND 1 low shelf, 2 peak, 3 high shelf, 4 high-pass.  HZ tenths of a hertz, 1000 to 160000.  Q thousandths, 300 to 2000.  DB hundredths, -1200 to 600
//
// Out of these limits, or not exactly this, and nothing of it is taken. A lift needs 150 Hz or more here, a high-pass a Q of 1.5 or less, and no side has more than 8 sections; what all sections do together (6 dB at the most, and nothing below 150 Hz)
// can only be reckoned with fractions, which the kernel does not do: the plug-in does, refuses it as a whole again, and says so. The same limits are in hal/Voice.h and in userspace/soundcheck/fit.py.
#pragma once
#include "AudioAbi.h"

namespace surface8 {
struct SoundVoice {
    static constexpr unsigned room = 1024;      // for the line
    M8VoiceValues values{};                     // SERIAL 0: none
    uint32_t parts = 0;
    // 0, or which number is not right, from 1.
    unsigned take(const char *text)
    {
        M8VoiceValues v{};
        unsigned at = 0;
        int32_t n = 0;
        bool good = true;
        const auto next = [&](int32_t from, int32_t to) {
            if (!good) return 0;
            ++at;
            while (*text == ' ') ++text;
            const bool minus = *text == '-';
            if (minus) ++text;
            unsigned digits = 0;
            for (n = 0; *text >= '0' && *text <= '9' && digits < 7; ++digits, ++text) n = n * 10 + (*text - '0');
            if (minus) n = -n;
            good = digits && digits < 7 && (*text == ' ' || *text == '\n' || !*text) && n >= from && n <= to;
            return n;
        };
        (void)next(1, 1);
        const uint32_t which = uint32_t(next(0, M8VoiceAll));
        for (auto &w : v.way) if (!(w = next(-1, 1))) good = false;
        for (auto &t : v.trim100) t = next(-600, 0);
        for (unsigned i = 0; i < 3; ++i) v.ceiling1000[i] = i ? next(200, 944) : next(100, 500);
        v.old100 = next(-600, 0);
        v.sections = next(0, M8VoiceSections);
        unsigned left = 0, right = 0;
        for (int32_t i = 0; good && i < v.sections; ++i) {
            auto &s = v.section[i];
            s.sides = next(1, 3);
            s.kind = next(M8VoiceLowShelf, M8VoiceHighPass);
            s.hz10 = next(1000, 160000);
            s.q1000 = next(300, 2000);
            s.db100 = s.kind == M8VoiceHighPass ? next(0, 0) : next(-1200, 600);
            left += s.sides & 1; right += s.sides >> 1;
            if ((s.db100 > 0 && s.hz10 < 1500) || (s.kind == M8VoiceHighPass && s.q1000 > 1500) || left > 8 || right > 8) good = false;
        }
        while (*text == ' ' || *text == '\n') ++text;
        if (good && *text) { good = false; ++at; }
        if (!good) return at;
        v.serial = values.serial + 1 ? values.serial + 1 : 1;
        values = v;
        parts = which;
        return 0;
    }
    // The line again. PRINT: snprintf.
    template<class Print> int line(char *to, unsigned size, Print print) const
    {
        const auto &v = values;
        int n = print(to, size, "1 %u %d %d %d %d %d %d %d %d %d", parts, v.way[0], v.way[1], v.trim100[0], v.trim100[1], v.ceiling1000[0], v.ceiling1000[1], v.ceiling1000[2], v.old100, v.sections);
        for (int32_t i = 0; i < v.sections && n > 0 && unsigned(n) < size; ++i) {
            const auto &s = v.section[i];
            n += print(to + n, size - unsigned(n), " %d %d %d %d %d", s.sides, s.kind, s.hz10, s.q1000, s.db100);
        }
        return n;
    }
};
} // namespace surface8
