// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// SoundVoice.h, the kernel's side of the speakers' values: what is taken, what is refused as a whole, and how they get to the plug-in. With a line as argument: whether it is taken, and it again.
#include "../../drivers/audio/SoundVoice.h"
#include "../../drivers/audio/SoundRing.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
using surface8::SoundVoice;
static std::string line(const SoundVoice &v) { char to[SoundVoice::room]; v.line(to, sizeof(to), snprintf); return to; }
int main(int argc, char **argv)
{
    SoundVoice v;
    if (argc > 1) { const unsigned no = v.take(argv[1]); printf("%u %s\n", no, line(v).c_str()); return no != 0; }
    const std::string good = "1 15 1 -1 0 -120 500 800 700 -130 2 3 4 1518 752 0 1 2 30000 1000 -450";
    assert(!v.take(good.c_str()) && v.values.serial == 1 && v.parts == 15 && line(v) == good);
    assert(!v.take((good + "\n").c_str()) && v.values.serial == 2);
    // Each number beyond its limit, and then nothing has changed.
    const struct { unsigned at; const char *to; } bad[] = {{1, "2"}, {2, "32"}, {2, "36"}, {2, "64"}, {2, "-1"}, {3, "0"}, {3, "2"}, {4, "-2"}, {5, "1"}, {6, "-601"}, {7, "501"}, {7, "99"}, {8, "945"}, {9, "199"}, {11, "17"}, {11, "-1"}, {12, "0"}, {12, "4"},
                                                             {13, "0"}, {13, "5"}, {14, "999"}, {14, "160001"}, {15, "299"}, {15, "2001"}, {16, "1"}, {21, "601"}, {21, "-1201"}, {5, "x"}, {5, ""}, {5, "1.5"}, {5, "0x1"}, {14, "99999999"}, {10, "1"}, {10, "-601"}};
    for (const auto &b : bad) {
        std::string text; unsigned n = 0;
        for (size_t at = 0; at <= good.size();) { const size_t end = good.find(' ', at) == std::string::npos ? good.size() : good.find(' ', at); if (n++) text += " "; text += n == b.at ? std::string(b.to) : good.substr(at, end - at); at = end + 1; }
        assert(v.take(text.c_str()) && v.values.serial == 2 && line(v) == good);
    }
    for (const char *t : {"", " ", "1", "1 7", "2 7 1 1 0 0 500 800 700 0 0", "1 7 1 1 0 0 500 800 700 0 1", "1 7 1 1 0 0 500 800 700 0 0 0", "1 7 1 1 0 0 500 800 700 0 0;", "1 7 1 1 0 0 500 800 700 0 1 3 4 30000 1501 0", "1 7 1 1 0 0 500 800 700 0 9 1 2 9000 900 -9 1 2 9000 900 -9 1 2 9000 900 -9 1 2 9000 900 -9 1 2 9000 900 -9 1 2 9000 900 -9 1 2 9000 900 -9 1 2 9000 900 -9 1 2 9000 900 -9", "1 7 1 1 0 0 500 800 700 0 1 3 2 1400 1000 100"})
        assert(v.take(t) && line(v) == good);
    assert(!v.take("1 0 1 1 0 0 500 800 700 0 0") && !v.parts && v.values.serial == 3);
    // Nonsense of every kind.
    srand(1);
    for (unsigned i = 0; i < 200000; ++i) {
        char t[80]; const unsigned n = unsigned(rand()) % sizeof(t);
        for (unsigned k = 0; k < n; ++k) t[k] = "0123456789 -.\nx"[rand() % 15];
        t[n ? n - 1 : 0] = 0;
        (void)v.take(t);
    }
    // The maker's sound works alone or with the rounding. Neither it nor its comparison is in a line.
    for (unsigned p = 0; p < 128; ++p) assert(SoundVoice::together(p) == (p < 32 || p == 32 || p == 36 || (p >= 64 && p < 80)));
    v.parts = 79; assert(line(v) == "1 15 1 1 0 0 500 800 700 0 0");
    // All sixteen sections fit into the room for the line.
    std::string many = "1 15 -1 -1 -600 -600 500 944 944 -600 16";
    for (unsigned i = 0; i < 16; ++i) many += (i < 8 ? " 1 2 160000 2000 -1200" : " 2 2 160000 2000 -1200");
    assert(!v.take(many.c_str()) && line(v) == many && many.size() + 1 < SoundVoice::room);
    // The number of a set is never 0, which means none.
    v.values.serial = ~0u; assert(!v.take(good.c_str()) && v.values.serial == 1);
    // To the plug-in: whole, and only when there is another set; the parts at any time. A beginning leaves them alone.
    alignas(8) static uint8_t page[16384]; static M8AudioClient client; static int16_t samples[2 * M8_CAPACITY];
    static_assert(sizeof(M8AudioStatus) <= M8VoiceAt && sizeof(M8VoiceValues) == 48 + 20 * M8VoiceSections && sizeof(M8AudioClient) == 48 && sizeof(M8FactoryValues) == 16 + M8FactoryRoom);
    surface8::SoundRing r; r.status = reinterpret_cast<M8AudioStatus *>(page); r.values = reinterpret_cast<M8VoiceValues *>(page + M8VoiceAt); r.client = &client; r.samples = samples;
    r.factory = reinterpret_cast<M8FactoryValues *>(page + M8FactoryAt);
    surface8::SoundFactory f;
    r.begin(M8Playback, 0, 1000);
    r.voice(5, 7, v.values, false, f);
    assert(r.values->parts == 7 && !(r.values->turn & 1) && r.values->turn && r.values->serial == 1 && !memcmp(r.values->way, v.values.way, sizeof(v.values) - 12));
    const uint32_t turn = r.values->turn;
    r.voice(5, 7, v.values, false, f); assert(r.values->turn == turn);
    r.voice(6, 0, v.values, false, f); assert(!r.values->parts && r.values->turn == turn + 2);
    // The picture on its head: what belongs to the left speaker goes with the samples of the right side.
    r.voice(6, 0, v.values, true, f);
    assert(r.values->way[0] == -1 && r.values->way[1] == 1 && r.values->trim100[0] == -120 && !r.values->trim100[1] && r.values->section[0].sides == 3 && r.values->section[1].sides == 2);
    // Another beginning has a page that knows nothing.
    r.begin(M8Playback, 0, 1000); memset(r.values, 0, sizeof(*r.values)); r.voice(6, 0, v.values, false, f); assert(r.values->serial == 1 && r.values->way[0] == 1);
    // The maker's values: bytes with a mark, whole or not at all.
    uint8_t made[M8FactoryRoom + 8];
    for (unsigned i = 0; i < sizeof(made); ++i) made[i] = uint8_t(rand());
    memcpy(made, "SFSOUND9", 8);
    assert(f.take(made, 648) && f.serial == 1 && f.bytes == 648 && !memcmp(f.values, made, 648) && !f.values[648] && f.sum() == (made[12] | made[13] << 8 | made[14] << 16 | uint32_t(made[15]) << 24));
    for (const uint32_t n : {0u, 4u, 60u, 647u, unsigned(M8FactoryRoom) + 4}) assert(!f.take(made, n) && f.serial == 1);
    made[3] ^= 1; assert(!f.take(made, 648) && f.serial == 1); made[3] ^= 1;
    assert(f.take(made, M8FactoryRoom) && f.serial == 2);
    r.voice(7, M8VoiceFactory, v.values, true, f);
    assert(!(r.values->turn & 1) && r.values->parts == M8VoiceFactory && r.factory->serial == 2 && r.factory->bytes == M8FactoryRoom && r.factory->crossed == 1 && !memcmp(r.factory->values, made, M8FactoryRoom));
    // The switch for everybody. Without values: there are none, whatever is asked; with them: one of two, and nothing else of the mask is reached.
    using surface8::SoundWord;
    surface8::SoundFactory empty;
    uint32_t parts = 0; bool other = true;
    char says[SoundWord::room];
    const auto is = [&](const char *want, const surface8::SoundFactory &of, uint64_t answer) { const int n = SoundWord::print(says, snprintf, parts, of, answer); return n == int(strlen(want)) && !strcmp(says, want); };
    assert(SoundWord::take("1", 1, empty, parts, other) == ENOENT && !parts && !other && is("v=1 on=0 there=0 why=0", empty, 0));
    assert(!SoundWord::take("0", 1, empty, parts, other) && !other);
    assert(!SoundWord::take("1", 1, f, parts, other) && other && parts == 36 && is("v=1 on=1 there=1 why=0", f, 0));
    assert(!SoundWord::take("1", 2, f, parts, other) && !other && parts == 36);        // once more, with the zero behind it: no change
    // What the plug-in said of these values, and of others before.
    assert(is("v=1 on=1 there=1 why=6", f, uint64_t(f.serial) << 32 | 6) && is("v=1 on=1 there=1 why=0", f, uint64_t(f.serial - 1) << 32 | 6) && is("v=1 on=1 there=1 why=0", f, uint64_t(f.serial) << 32));
    for (const auto &[word, length] : {std::pair<const char *, unsigned>{"", 0}, {"", 1}, {"2", 1}, {"/", 1}, {"36", 2}, {"1\n", 2}, {"1 ", 2}, {"01", 2}, {"-1", 2}, {"on", 2}, {"1\0\0", 3}, {"\1\0\0", 4}})
        for (const uint32_t was : {0u, 15u, 36u}) { parts = was; assert(SoundWord::take(word, length, f, parts, other) == EINVAL && parts == was && !other); }
    parts = 15; assert(!SoundWord::take("0", 2, f, parts, other) && other && !parts && is("v=1 on=0 there=1 why=0", f, 0));
    // In digits, in place.
    std::string digits; char two[3];
    for (unsigned i = 0; i < 100; ++i) { snprintf(two, 3, "%02x", made[i]); digits += two; }
    std::string text = digits + "\n";
    assert(surface8::SoundFactory::digits(text.data()) == 100 && !memcmp(text.data(), made, 100));
    for (const char *t : {"", "\n", "5", "53 46", "534G", "0x53", "5346\n ", "53A6"}) { text = t; const uint32_t n = surface8::SoundFactory::digits(text.data()); assert(n == (strcmp(t, "5346\n ") ? 0u : 2u)); }
    printf("PASS\n");
}
