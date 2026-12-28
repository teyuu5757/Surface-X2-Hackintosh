// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../../drivers/display/SurfaceScanout.h"
#include <cassert>
#include <cstring>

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
}
