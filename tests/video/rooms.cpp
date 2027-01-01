// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/video/VideoRoom.h: films that come, shrink and go in any order, against a map of the addresses in pieces of 1 MiB.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <random>
#include <vector>
#include "../../drivers/video/VideoRoom.h"
using surface9::Room;
using Rooms = surface9::FilmRooms;

int main()
{
    std::mt19937 dice(20761);
    const auto any = [&](uint32_t n) { return uint32_t(dice() % n); };
    constexpr uint32_t mib = 1u << 20;
    unsigned opened = 0, tight = 0, refused = 0;
    const auto play = [&](const auto &parts) {
    std::vector<Room> films;
    for (unsigned step = 0; step < 60000; ++step) {
        const unsigned what = any(10);
        if (what < 3 && !films.empty()) { films.erase(films.begin() + any(uint32_t(films.size()))); continue; }
        if (what < 5 && !films.empty()) { Room &r = films[any(uint32_t(films.size()))]; r.to = r.from + (1 + any(r.bytes() / mib)) * mib; continue; }
        if (films.size() == Rooms::most) continue;
        const uint32_t want = (1 + any(any(4) ? 200 : 1300)) * mib, least = (1 + any(want / mib)) * mib;
        // What there is, piece by piece: the smallest gap for WANT, else the largest for LEAST.
        uint32_t best = 0, largest = 0;
        for (const Room &part : parts) {
            uint32_t run = 0;
            for (uint32_t at = part.from; at <= part.to; at += mib) {
                bool taken = at == part.to;
                for (const Room &f : films) taken |= at >= f.from && at < f.to;
                if (!taken) { run += mib; continue; }
                if (run >= want && (!best || run < best)) best = run;
                if (run > largest) largest = run;
                run = 0;
            }
        }
        Room r;
        const bool found = Rooms::find(parts, films.data(), unsigned(films.size()), want, least, r);
        assert(found == (best || largest >= least));
        if (!found) { ++refused; continue; }
        assert(r.bytes() == (best ? want : largest));
        // It begins at the front of the gap that was chosen, and that is the smallest one: the large ones are kept for large films.
        uint32_t end = r.from;
        for (bool taken = false; !taken; end += taken ? 0 : mib) {
            for (const Room &part : parts) taken |= end == part.to;
            for (const Room &f : films) taken |= end >= f.from && end < f.to;
        }
        assert(end - r.from == (best ? best : largest));
        bool inside = false;
        for (const Room &part : parts) inside |= r.from >= part.from && r.to <= part.to;
        assert(inside);
        for (const Room &f : films) assert(r.to <= f.from || f.to <= r.from);
        best ? ++opened : ++tight;
        films.push_back(r);
    }
    };
    play(Rooms::others);
    play(Rooms::pictureRooms);
    Room r;
    assert(!Rooms::find(Rooms::others, nullptr, 0, 0, 0, r) && !Rooms::find(Rooms::others, nullptr, 0, 0xffffffff, 1417u << 20, r) && Rooms::find(Rooms::others, nullptr, 0, 0xffffffff, 1416u << 20, r));
    assert(!Rooms::find(Rooms::pictureRooms, nullptr, 0, 0xffffffff, 1849u << 20, r) && Rooms::find(Rooms::pictureRooms, nullptr, 0, 0xffffffff, 1848u << 20, r));
    assert(opened > 1000 && tight > 1000 && refused > 1000);
    // As the firmware asked on the Surface: 7 pictures for H.264 in 4K at level 5.2, 7 to 8 for HEVC, 11 for AV1 in 1080p; and as many as there are at most.
    static_assert(Rooms::usual(Rooms::Avc, 3840, 2160, 16) == 8 && Rooms::usual(Rooms::Hevc, 3840, 2160, 8) == 9 && Rooms::usual(Rooms::Av1, 1920, 1080, 8) >= 11);
    static_assert(Rooms::usual(Rooms::Avc, 208, 144, 0) == 18 && Rooms::usual(Rooms::Avc, 8192, 4352, 19) == 8 && Rooms::usual(Rooms::Hevc, 1920, 1088, 8) == 18);
    static_assert(Rooms::blocksOf(6016, 1384) == 376 * 87);
    printf("PASS the rooms: %u films with all the room they may need, %u with less, %u refused\n", opened, tight, refused);
}
