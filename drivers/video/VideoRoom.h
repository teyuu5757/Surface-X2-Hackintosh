// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Where the buffers of a film lie for the video unit. Upstream has two places of almost 1 GiB, whatever is in them, and so two films; here a film
// gets what its size needs, and up to sixteen fit beside each other. These are addresses: the memory behind them is only what the buffers take.
//
// When a film is opened, nobody knows yet how many pictures the unit wants to keep: its firmware says so with the first one. Until then the film has
// room for the most there can be (18), or, if that is not free any more, for what its kind, size and level allow; after that only what it uses.
#pragma once
#include <stdint.h>

namespace surface9 {
struct Room { uint32_t from = 0, to = 0; uint32_t bytes() const { return to - from; } };

struct FilmRooms {
    // Pictures and everything else are reached by streams of their own, with an address space for each (glymur.dtsi, iris_get_cb_dev). Of both the unit
    // is given 0x25800000 to 0xe0000000. In the one lie also the queues of the firmware and what the encoder has beside its pictures, in the other the
    // encoder's pictures. A film of 7680 x 4320 needs up to 813 MiB of the one and 1.5 GiB of the other.
    static constexpr Room others[] = {{0x25800000, 0x7e000000}, {0x99000000, 0xe0000000}}, pictureRooms[] = {{0x25800000, 0x99000000}, {0xad000000, 0xe0000000}};
    // iris_platform_vpu3x.c, mahua_data: sixteen sessions, and together not more than two pictures of 8192 x 4352, in blocks of 16 x 16.
    static constexpr unsigned most = 16, blocks = 2 * (8192 * 4352 / 256);
    static constexpr unsigned pictures = 18;
    // All films together: memory that the system cannot take back while they are open. One in 8K with 10 bits has 2.2 GiB before its first picture.
    static constexpr uint32_t memory = 2560u << 20;

    static constexpr unsigned blocksOf(unsigned w, unsigned h) { return ((w + 15) / 16) * ((h + 15) / 16); }

    // The smallest gap in PARTS that has WANT; without one the largest, if it has LEAST. USED: the rooms that are taken, in any order.
    template<unsigned N> static bool find(const Room (&parts)[N], const Room *used, unsigned count, uint32_t want, uint32_t least, Room &out)
    {
        Room best{}, largest{};
        for (const Room &part : parts) {
            for (uint32_t at = part.from; at < part.to;) {
                uint32_t end = part.to, next = part.to;
                for (unsigned i = 0; i < count; ++i) {
                    if (used[i].from >= used[i].to || used[i].to <= at || used[i].from >= end) continue;
                    end = used[i].from <= at ? at : used[i].from;       // the next one that is taken, or the one AT lies in
                    next = used[i].to;
                }
                const Room gap{at, end};
                if (gap.bytes() >= want && (!best.bytes() || gap.bytes() < best.bytes())) best = gap;
                if (gap.bytes() > largest.bytes()) largest = gap;
                at = next;
            }
        }
        if (!want || !least) return false;
        if (best.bytes()) { out = {best.from, best.from + want}; return true; }
        if (largest.bytes() < least) return false;
        out = largest;
        return true;
    }

    // The most pictures that the firmware asks for in a film that keeps to its level: those that others refer to (H.264 table A-1, H.265 A.4.2),
    // and two more, as measured on the Surface: 7 for H.264 and 7 to 8 for HEVC in 4K. One is added for safety. LEVEL is the firmware's number for it.
    enum Kind : unsigned { Avc, Hevc, Vp9, Av1 };
    static constexpr unsigned usual(Kind kind, unsigned w, unsigned h, unsigned level)
    {
        unsigned n = kind == Av1 ? 10 : 8;
        if (kind == Avc) {
            const unsigned held = level >= 17 ? 696320 : level >= 14 ? 184320 : level >= 13 ? 34816 : 32768;
            n = held / (blocksOf(w, h) ? blocksOf(w, h) : 1);
        } else if (kind == Hevc) {
            const uint64_t largest = level >= 10 ? 35651584 : level >= 7 ? 8912896 : 2228224, now = uint64_t(w) * h;
            n = now <= largest / 4 ? 16 : now <= largest / 2 ? 12 : now <= largest / 4 * 3 ? 8 : 6;
        }
        n = (n < 1 ? 1 : n > 16 ? 16 : n) + 3;
        return n > pictures ? pictures : n;
    }
};
} // namespace surface9
