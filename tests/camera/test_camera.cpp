// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The cameras' parts that need no camera: the list of settings, the header of a picture, and the picture made from raw dots.
#include "../../drivers/camera/CameraTake.h"
extern "C" {
#include "../../drivers/camera/SurfaceISP.h"
}
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
using surfacecam::CameraMode;
static ScFrame header(uint32_t w, uint32_t h, uint32_t bayer)
{
    ScFrame f{};
    f.magic = SC_MAGIC; f.version = SC_VERSION; f.sequence = 1; f.timestampNs = 1; f.width = w; f.height = h; f.stride = (w * 10 / 8 + 15) & ~15u; f.bytes = f.stride * h;
    f.packing = SC_RAW10; f.bayer = bayer; f.black = 64;
    return f;
}
int main()
{
    static CameraMode m;
    const std::string good = "size 3840 2640 6752 3554 RGGB\ninit 0136 13 1 0\nmode 0340 0de2 2 0\nstart 0100 1 1 0\nstop 0100 0 1 500\n";
    assert(m.read(good.data(), uint32_t(good.size())) && m.count == 4 && m.stride() == 4800 && m.bytes() == 12672000 && m.dots == 0);
    assert(m.list[0].part == 'i' && m.list[0].at == 0x136 && m.list[0].value == 0x13 && m.list[1].value == 0xde2 && m.list[1].bytes == 2 && m.list[2].part == 's' &&
           m.list[3].part == 'e' && m.list[3].wait == 500);
    for (const char *bad : {"", "size 3840 2640 6752 3554 RGGB\n", "size 640 480 1 500 RGGB\ninit 1 1 1 0\ninit 1 1 1 0\ninit 1 1 1 0\n", "size 3840 2640 6752 3554 RGGB\ninit 1 100 1 0\nmode 1 1 1 0\nstart 1 1 1 0\n",
                            "size 3840 2640 6752 3554 RGGB\nhello 1 1 1 0\n", "init", "size 3840"})
        assert(!m.read(bad, uint32_t(strlen(bad))));
    // Every beginning of a good list is refused or read, and never read beyond.
    for (uint32_t n = 0; n < good.size(); ++n) { std::vector<char> part(good.begin(), good.begin() + n); (void)m.read(part.data(), n); }

    ScFrame f = header(3840, 2640, SC_RGGB);
    assert(sc_valid_frame(&f, f.bytes) && !sc_valid_frame(&f, f.bytes - 1));
    ScFrame wrong = f; wrong.slot = SC_SLOTS; assert(!sc_valid_frame(&wrong, f.bytes));
    wrong = f; wrong.stride = 4000; assert(!sc_valid_frame(&wrong, f.bytes));

    // Eight bars as the front camera sends them: white, yellow, cyan, green, magenta, red, blue, black. Both orders of the dots, and no seam
    // where the bands of the picture meet.
    for (uint32_t bayer : {uint32_t(SC_RGGB), uint32_t(SC_BGGR)}) {
        f = header(3840, 2640, bayer);
        std::vector<uint8_t> raw(f.bytes);
        for (uint32_t y = 0; y < f.height; ++y)
            for (uint32_t x = 0; x < f.width; ++x) {
                const unsigned bar = x * 8 / f.width, colours = 7 - bar, red = bayer == SC_RGGB ? 0 : 3, dot = (y & 1) * 2 + (x & 1);
                static constexpr unsigned has[8][3] = {{1, 1, 1}, {1, 1, 0}, {0, 1, 1}, {0, 1, 0}, {1, 0, 1}, {1, 0, 0}, {0, 0, 1}, {0, 0, 0}};
                (void)colours;
                const unsigned v = has[bar][dot == red ? 0 : dot == (red ^ 3) ? 2 : 1] ? 200 : 16;
                raw[y * f.stride + x / 4 * 5 + x % 4] = uint8_t(v);
            }
        std::vector<uint8_t> out(1280 * 720 * 4), again(1280 * 720 * 4);
        assert(sc_render(&f, raw.data(), raw.size(), out.data(), 5120, out.size(), false) && sc_render(&f, raw.data(), raw.size(), again.data(), 5120, again.size(), false) && out == again);
        for (unsigned bar = 0; bar < 8; ++bar) {
            const uint8_t *p = &out[(360 * 1280 + bar * 160 + 80) * 4];
            static constexpr unsigned has[8][3] = {{1, 1, 1}, {1, 1, 0}, {0, 1, 1}, {0, 1, 0}, {1, 0, 1}, {1, 0, 0}, {0, 0, 1}, {0, 0, 0}};
            for (unsigned c = 0; c < 3; ++c) assert(has[bar][c] ? p[2 - c] > 180 : p[2 - c] < 20);
        }
        for (unsigned y = 1; y < 720; ++y) assert(!memcmp(&out[y * 5120], &out[0], 5120));
    }
    printf("PASS\n");
}
