// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.2.0. The values of the speakers' sound (hal/Voice.h) on their way from root, or from a file, to the sound plug-in. One line of whole numbers:
//
//   1 PARTS  WAY WAY  TRIM TRIM  LOW MIDDLE HIGH  OLD  N  and N times  SIDES KIND HZ Q DB
//
//   PARTS   what works: 1 these values (and then the bands always), 2 the limiter in bands, 4 rounding with dither, 8 the correction of second harmonics in the speaker block;
//           16 alone: the old sound turned down by OLD, to compare the two at the same loudness. The maker's sound (32) is in no line: debug.surface_sound_factory switches it on
//   WAY     left, right: 1, or -1 if that side is turned
//   TRIM    left, right: hundredths of a dB, -600 to 0
//   LOW..   what each band may have of full scale, in thousandths: 100 to 500, and 200 to 944
//   OLD     hundredths of a dB, -600 to 0
//   SIDES   1 left, 2 right, 3 both.  KIND 1 low shelf, 2 peak, 3 high shelf, 4 high-pass.  HZ tenths of a hertz, 1000 to 160000.  Q thousandths, 300 to 2000.  DB hundredths, -1200 to 600
//
// Out of these limits, or not exactly this, and nothing of it is taken. A lift needs 150 Hz or more here, a high-pass a Q of 1.5 or less, and no side has more than 8 sections; what all sections do together (6 dB at the most, and nothing below 150 Hz)
// can only be reckoned with fractions, which the kernel does not do: the plug-in does, refuses it as a whole again, and says so. The same limits are in hal/Voice.h and in userspace/soundcheck/fit.py.
#pragma once
#include <sys/errno.h>
#include "AudioAbi.h"

namespace surface8 {
struct SoundVoice {
    static constexpr unsigned room = 1024;      // for the line
    M8VoiceValues values{};                     // SERIAL 0: none
    uint32_t parts = 0;
    // The maker's sound has an equaliser and limits of its own, and its values know nothing of the chip's correction.
    // And the old sound is turned down for one comparison or for the other.
    static bool together(uint32_t which) { return !(which & ~(which & M8VoiceFactory ? uint32_t(M8VoiceFactory | M8VoiceRound) : which & M8VoiceEven ? uint32_t(M8VoiceEven | (M8VoiceAll & ~M8VoiceMatch)) : uint32_t(M8VoiceAll))); }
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
        int n = print(to, size, "1 %u %d %d %d %d %d %d %d %d %d", parts & ~uint32_t(M8VoiceEven), v.way[0], v.way[1], v.trim100[0], v.trim100[1], v.ceiling1000[0], v.ceiling1000[1], v.ceiling1000[2], v.old100, v.sections);
        for (int32_t i = 0; i < v.sections && n > 0 && unsigned(n) < size; ++i) {
            const auto &s = v.section[i];
            n += print(to + n, size - unsigned(n), " %d %d %d %d %d", s.sides, s.kind, s.hz10, s.q1000, s.db100);
        }
        return n;
    }
};
// The maker's values (hal/FactorySound.h), which drivers/audio/factory has read on this very machine. For the kernel they are bytes: it looks at their number and their mark. The rest does the plug-in, and refuses
// them as a whole.
struct SoundFactory {
    uint8_t values[M8FactoryRoom]{};
    uint32_t bytes = 0, serial = 0;             // SERIAL 0: none
    bool take(const uint8_t *from, uint32_t n)
    {
        if (n < 64 || n > M8FactoryRoom || n % 4) return false;
        for (unsigned i = 0; i < 7; ++i) if (from[i] != uint8_t("SFSOUND"[i])) return false;
        for (unsigned i = 0; i < M8FactoryRoom; ++i) values[i] = i < n ? from[i] : 0;
        bytes = n;
        serial = serial + 1 ? serial + 1 : 1;
        return true;
    }
    // The sum that the values carry, to tell one set from another.
    uint32_t sum() const { return serial ? uint32_t(values[12]) | uint32_t(values[13]) << 8 | uint32_t(values[14]) << 16 | uint32_t(values[15]) << 24 : 0; }
    // Two hexadecimal digits for each byte, for root's sysctl writes only text. In place; how many bytes it was, 0 if it is anything else.
    static uint32_t digits(char *text)
    {
        uint32_t n = 0;
        for (; text[n] && text[n] != '\n'; ++n) {
            const char c = text[n];
            const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (v < 0) return 0;
            text[n / 2] = char(n % 2 ? text[n / 2] | v : v << 4);
        }
        return n % 2 ? 0 : n / 2;
    }
};
// The words of debug.surface_sound_factory: the maker's sound or the original one, for everybody, without a password, as debug.surface_mode. The control center relies on "v=1": another form would have another number.
struct SoundWord {
    static constexpr unsigned room = 64;
    // 0 or 1 as a character, and behind it at most the zero that sysctl(8) writes as well. OTHER: PARTS is another one now.
    static int take(const char *word, unsigned length, const SoundFactory &maker, uint32_t &parts, bool &other)
    {
        other = false;
        if (!length || length > 2 || (length == 2 && word[1]) || (word[0] != '0' && word[0] != '1')) return EINVAL;
        const uint32_t wanted = word[0] == '1' ? uint32_t(M8VoiceFactory | M8VoiceRound) : 0;
        if (wanted && !maker.serial) return ENOENT;
        other = parts != wanted;
        parts = wanted;
        return 0;
    }
    // ANSWER: the plug-in's, the number of the values that it has looked at and below it why it refused them. What it said of others before counts for nothing.
    template<class Print> static int print(char *to, Print put, uint32_t parts, const SoundFactory &maker, uint64_t answer)
    {
        return put(to, room, "v=1 on=%u there=%u why=%u", unsigned(!!(parts & M8VoiceFactory)), unsigned(!!maker.serial), maker.serial && uint32_t(answer >> 32) == maker.serial ? unsigned(uint32_t(answer)) : 0u);
    }
};
} // namespace surface8
