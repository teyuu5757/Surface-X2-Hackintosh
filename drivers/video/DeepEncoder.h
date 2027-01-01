// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.10.25. Encoding HEVC with 10 bits (Main 10, for films in HDR). Until then the unit encoded 8 bits only, and a film in HDR was first made one of 8 bits
// and then encoded by the processor.
//
// What is different for the unit: each sample has two bytes, with the value in the upper ten bits (P010, which is macOS's x420); the pictures it keeps to
// compare with are packed, three samples in four bytes (TP10), in tiles of 48 x 4; and some lines of its scratch memory are longer. The sizes are those of
// Linux's iris_vpu_buffer.c, read as a specification (IS_TEN_BIT; nobody calls it with that there yet). HOW is the word that the helper program sends along.
#pragma once
#include <stdint.h>

namespace surface9 {
struct DeepEncoder {
    // HOW: how many bits in the lowest byte, 0 as 8; then the code points of ISO 23091-2 for primaries, transfer and, with seven bits, matrix; last, full range.
    uint32_t how;
    bool deep() const { return (how & 255) == 10; }
    bool known() const { return !(how & 255) || (how & 255) == 8 || deep(); }
    uint32_t primaries() const { return said(how >> 8 & 255); }
    uint32_t transfer() const { return said(how >> 16 & 255); }
    uint32_t matrix() const { return said(how >> 24 & 127); }
    bool full() const { return how >> 31; }
    static uint32_t said(uint32_t v) { return v ? v : 2; }       // unspecified

    static constexpr uint32_t up(uint32_t v, uint32_t a) { return (v + a - 1) / a * a; }
    // SIZES as they are for 8 bits, made right for 10. PIPES: of the unit.
    template<class Sizes> static void sizes(uint32_t width, uint32_t height, uint32_t pipes, Sizes &s)
    {
        const uint32_t w = up(width, 32), h = up(height, 32);
        s.stride_y = up(2 * width, 256);
        s.scanline_y = up(height, 32);
        s.raw_bytes = up(s.stride_y * (s.scanline_y + up((height + 1) / 2, 16)), 4096);

        const uint32_t step = 256u << (pipes - 1);
        const auto data = [w](uint32_t bits) { return up(bits * w + 1024, 256) + 2 * up((bits * w + 1024) >> 1, 256); };
        const auto left = [h, step](uint32_t bytes) { return up(2 * bytes * h + 256, step); };
        const auto notes = [h, pipes](uint32_t rows) { return up(256 + 64 * (h / rows), 256) * pipes; };
        s.line_bytes = up(s.line_bytes + data(10) - data(8) + left(2) - left(1) + notes(32) - notes(64) + notes(16) - notes(32) + up(3 * w, 256) - up(2 * w, 256), 4096);

        const uint32_t row = up(up(w, tile) / 3 * 4, 128);
        const uint32_t marks = up(up((w + 47) / 48, 64) * up((h + 3) / 4, 16), 4096);
        const uint32_t kept = up(row * up(h, 32), 4096) + up(row * up((h + 1) / 2, 32), 4096) + 2 * marks;
        s.dpb_bytes = up(4 * kept + 4096, 4096);
        s.vpss_bytes = s.stride_y / 2 != w || s.scanline_y != h ? up(kept, 4096) : 0;
    }
    static constexpr uint32_t tile = 192;
};
} // namespace surface9
