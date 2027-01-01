// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include "../../drivers/display/SurfaceScanout.h"
#include <cassert>
#include <cstring>
#include <vector>

int main()
{
    // The upstream CPU Metal display can expose a plain or 16-line row.
    assert(SurfaceScanout::losslessValidBpe(4) && SurfaceScanout::losslessValidBpe(1024));
    assert(SurfaceScanout::losslessValidBpe(1) && !SurfaceScanout::losslessValidBpe(2));
    assert(SurfaceScanout::losslessLinearRowBytes(3200, 800) == 3200);
    assert(SurfaceScanout::losslessLinearRowBytes(51200, 800) == 3200);
    assert(SurfaceScanout::losslessLinearRowBytes(184320, 2880) == 11520);
    // Pixel rows and GOP rows have different padding.
    uint8_t desktop[16], output[32], sprite[16], main[24], pointer[16] = {};
    memset(output, 0xed, sizeof(output));
    memset(main, 40, sizeof(main));
    main[12] = 90;
    SurfaceScanout s{2, 2, 16, output, desktop, sprite, false, 0, 0, 0, 0};
    SurfaceScanout::Pixels frame{main, 12, 2, 2};
    SurfaceScanout::Pixels cursor{pointer, 8, 2, 2}, hidden{};
    pointer[12] = 64;
    pointer[15] = 128;
    s.present(nullptr, &cursor, -1, -1);
    assert(output[0] == 0xed);
    s.present(&frame, nullptr, 0, 0);
    assert(output[0] == 84 && output[1] == 20 && output[3] == 255);
    assert(output[16] == 90 && output[8] == 0xed && output[24] == 0xed);
    s.present(nullptr, &cursor, 0, 0);
    assert(output[0] == 40 && output[16] == 90 && output[20] == 84);
    s.moveCursor(-1, -1, true);
    assert(output[0] == 84 && output[20] == 40);
    s.moveCursor(-1, -1, false);
    assert(output[0] == 40);
    s.moveCursor(0, 0, true);
    assert(output[20] == 84);
    s.present(nullptr, &hidden, 0, 0);
    assert(output[20] == 40);
    s.present(nullptr, &cursor, INT32_MIN, INT32_MAX);
    assert(memcmp(output, main, 8) == 0 && memcmp(output+16, main+12, 8) == 0);
    // The display is put out: black, also for frames and a pointer that still come, and the padding of the rows is not picture.
    s.present(nullptr, &cursor, 0, 0);
    s.goOut();
    auto black = [&] { for (unsigned i = 0; i < 32; ++i) if (output[i]) return false; return true; };
    assert(black());
    main[0] = 77;
    s.present(&frame, nullptr, 0, 0);
    s.moveCursor(-1, -1, true);
    s.present(nullptr, &cursor, 0, 0);
    s.goOut();
    assert(black() && desktop[0] == 77);
    s.comeBack();
    assert(output[0] == 77 && output[16] == 90 && output[20] == 84);     // the newest frame, with the pointer
    s.present(nullptr, &hidden, 0, 0);
    s.comeBack();
    assert(!memcmp(output, main, 8) && !memcmp(output + 16, main + 12, 8));
    // Before there was any picture the console is not touched when it comes back.
    uint8_t text[32], none[16];
    memset(text, 0x55, sizeof(text));
    SurfaceScanout early{2, 2, 16, text, none, sprite, false, 0, 0, 0, 0};
    early.goOut();
    early.comeBack();
    assert(text[0] == 0x55 && text[31] == 0x55);

    // 27.3-1.1.4: a picture smaller than the panel, by the processor: in the middle, black around it, and nothing is left of what stood there before or stands there after.
    using surface6::FramePlace;
    constexpr uint32_t W = 20, H = 12, R = W * 4 + 16, w = 16, h = 8;
    std::vector<uint8_t> panel(R * H, 0xed), kept(W * 4 * H), glyph(SurfaceScanout::cursorBytes), full(W * 4 * H, 33), part((w * 4 + 64) * h, 0xbd), arrow(16, 0);
    for (uint32_t j = 0; j < h; ++j) for (uint32_t i = 0; i < w * 4; ++i) part[j * (w * 4 + 64) + i] = uint8_t(50 + j * 16 + i / 4);
    for (int i = 0; i < 4; ++i) { arrow[i] = 200; }
    arrow[3] = 255;                                                 // one pixel of the pointer is not clear
    SurfaceScanout p{W, H, R, panel.data(), kept.data(), glyph.data(), false, 0, 0, 0, 0};
    SurfaceScanout::Pixels whole{full.data(), W * 4, W, H}, small{part.data(), w * 4 + 64, w, h}, point{arrow.data(), 8, 2, 2};
    const auto shown = [&](bool isSmall, int cx, int cy) {
        for (uint32_t j = 0; j < H; ++j) {
            for (uint32_t i = 0; i < W; ++i) {
                const uint8_t *o = &panel[j * R + i * 4];
                if (int(i) == cx && int(j) == cy) { if (o[0] != 200 || o[3] != 255) return false; continue; }
                const bool in = i >= 2 && i < 18 && j >= 2 && j < 10;
                const uint8_t want = !isSmall ? 33 : in ? uint8_t(50 + (j - 2) * 16 + i - 2) : 0;
                if (o[0] != want || o[3] != (isSmall && !in ? 255 : want)) return false;
            }
            for (uint32_t i = W * 4; i < R; ++i) if (panel[j * R + i] != 0xed) return false;     // the padding of the rows is not picture
        }
        return true;
    };
    const auto middle = FramePlace::middle(w, h, W, H, {0, 4, int(w), int(h)});        // the system has it at the lower edge
    p.present(&whole, &point, 5, 6);
    assert(shown(false, 5, 6));
    for (int again = 0; again < 2; ++again) {
        p.coming = middle;
        p.present(&small, nullptr, 0, 0);                           // only the picture: the pointer that was at 5, 6 goes along with it
        assert(shown(true, 7, 4));
        p.moveCursor(0, 4, true);                                   // the picture's first pixel, as the system has it
        assert(shown(true, 2, 2));
        p.moveCursor(15, 11, true);
        assert(shown(true, 17, 9));
        p.moveCursor(0, 0, true);                                   // on the black above it
        assert(!shown(true, -1, -1) || p.y < 0);
        p.present(nullptr, &point, 5, 6);
        assert(shown(true, 7, 4));
        p.goOut();
        p.present(&small, nullptr, 0, 0);
        for (uint32_t j = 0; j < H; ++j) for (uint32_t i = 0; i < W * 4; ++i) assert(!panel[j * R + i]);
        p.comeBack();
        for (uint32_t j = 0; j < H; ++j) for (uint32_t i = W * 4; i < R; ++i) panel[j * R + i] = 0xed;
        assert(shown(true, 7, 4));
        p.coming = FramePlace{};
        p.present(&whole, nullptr, 0, 0);
        assert(shown(false, 5, 6));
    }

    // At another size, by the processor. The same size is the same picture, and one colour stays that colour.
    using surface6::Stretch;
    for (uint32_t to = 1; to < 40; ++to) for (uint32_t from = 1; from < 80; ++from) for (uint32_t i = 0; i < to; ++i) {
        const auto s = Stretch::step(i, to, from);
        const double at = (i + 0.5) * from / to - 0.5, got = s.at + s.weight / 256.0, want = at < 0 ? 0 : at > from - 1 ? from - 1 : at;
        assert(s.at < from && s.next < from && (s.next == s.at || s.next == s.at + 1) && s.weight < 256 && got - want < 0.005 && want - got < 0.005);
        if (to == from) assert(s.at == i && !s.weight);
    }
    assert(Stretch::mix(0xff00ff00, 0xff00ff00, 77) == 0xff00ff00 && Stretch::mix(0, 0xffffffff, 128) == 0x80808080 && Stretch::mix(0x12345678, 0xffffffff, 0) == 0x12345678);
    // A ramp of twice the width and height, and one of half of them: each comes out as a ramp over the whole panel, with the pointer at the size that it has there.
    for (const uint32_t twice : {2u, 1u}) {
        const uint32_t sw = W * twice / (twice == 1 ? 2 : 1), sh = H * twice / (twice == 1 ? 2 : 1);
        std::vector<uint8_t> ramp(sw * 4 * sh);
        for (uint32_t j = 0; j < sh; ++j) for (uint32_t i = 0; i < sw; ++i) {
            uint8_t *o = &ramp[(j * sw + i) * 4];
            o[0] = uint8_t((2 * i + 1) * 100 / sw); o[1] = uint8_t((2 * j + 1) * 100 / sh); o[2] = 9; o[3] = 255;
        }
        SurfaceScanout::Pixels scaled{ramp.data(), sw * 4, sw, sh};
        std::vector<uint8_t> solid(8 * 8 * 4, 255);
        SurfaceScanout::Pixels big{solid.data(), 32, 8, 8};
        big.shownW = 4; big.shownH = 3;
        p.coming = FramePlace::of(sw, sh, W, H, {0, 0, int(W), int(H)});
        assert(p.coming.scaled);
        p.present(&scaled, &big, 6, 5);
        assert(p.cw == 4 && p.ch == 3 && p.x == 6 && p.y == 5);
        for (uint32_t j = 0; j < H; ++j) for (uint32_t i = 0; i < W; ++i) {
            const uint8_t *o = &panel[j * R + i * 4];
            if (i >= 6 && i < 10 && j >= 5 && j < 8) { assert(o[0] == 255 && o[1] == 255); continue; }
            const int x = int((2 * i + 1) * 100 / W), y = int((2 * j + 1) * 100 / H);
            assert(o[0] - x <= 5 && x - o[0] <= 5 && o[1] - y <= 9 && y - o[1] <= 9 && o[2] == 9 && o[3] == 255);
        }
        big.shownW = SurfaceScanout::cursorMax + 1;                 // larger than there is room for: as it is
        p.present(nullptr, &big, 6, 5);
        assert(p.cw == 8 && p.ch == 8);
        p.coming = FramePlace{};
        p.present(&whole, &point, 5, 6);
        assert(shown(false, 5, 6));
    }
}
