// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// All input and output rows are linear BGRA. The firmware mapping is
// write-only. A tightly packed copy of the last desktop backs the cursor.
struct SurfaceScanout {
    static constexpr uint32_t cursorMax = 256;
    static constexpr uint32_t cursorBytes = cursorMax * cursorMax * 4;
    // X1EGopDisplay's interpretation of CPU Metal's linear '&BGA' plane.
    // Some IOSurfaces describe a 16-line tile row instead of a pixel row.
    static constexpr bool losslessValidBpe(uint64_t bpe)
    {
        return bpe == 4u || bpe == 1u || bpe == 1024u;
    }

    static constexpr uint64_t losslessLinearRowBytes(uint64_t planeRowBytes, uint64_t width)
    {
        const uint64_t linear = planeRowBytes / 16u;
        if (width && (planeRowBytes % 16u) == 0 && linear >= width * 4u &&
            linear < ((width + 15u) & ~15ULL) * 4u + 64u)
            return linear;
        return planeRowBytes;
    }

    uint32_t width, height, row;
    uint8_t *output, *desktop, *cursor;
    bool ready;
    int32_t x, y;
    uint32_t cw, ch;
    bool cursorVisible = true;

    struct Pixels {
        const uint8_t *bytes;
        uint64_t stride;
        uint32_t w, h;
    };

    void drawCursor(bool restore)
    {
        if (!ready || !cw || !ch || (!restore && !cursorVisible)) return;
        for (uint32_t j = 0; j < ch; ++j) {
            const int64_t dy = (int64_t)y + j;
            if (dy < 0 || dy >= height) continue;
            for (uint32_t i = 0; i < cw; ++i) {
                const int64_t dx = (int64_t)x + i;
                if (dx < 0 || dx >= width) continue;
                const auto *bg = desktop + (dy * width + dx) * 4;
                auto *out = output + dy * row + dx * 4;
                const auto *fg = cursor + (j * cw + i) * 4;
                if (restore || !fg[3]) {
                    __builtin_memcpy(out, bg, 4);
                    continue;
                }
                // Cursor colors are already premultiplied by alpha.
                for (unsigned c = 0; c < 3; ++c) {
                    unsigned v = fg[c] + (bg[c] * (255 - fg[3]) + 127) / 255;
                    out[c] = v > 255 ? 255 : v;
                }
                out[3] = 255;
            }
        }
    }

    void moveCursor(int32_t px, int32_t py, bool visible)
    {
        if (cursorVisible) drawCursor(true);
        x = px;
        y = py;
        cursorVisible = visible;
        drawCursor(false);
    }

    // Null layer leaves its old contents intact. An explicit empty
    // pointer layer hides the cursor. No source pointer survives the call.
    void present(const Pixels *frame, const Pixels *pointer, int32_t px, int32_t py)
    {
        if (frame) {
            const uint32_t bytes = width * 4;
            for (unsigned j = 0; j < height; ++j) {
                uint8_t *dst = desktop + j * bytes;
                __builtin_memcpy(dst, frame->bytes + j * frame->stride, bytes);
                __builtin_memcpy(output + j * row, dst, bytes);
            }
            ready = true;
        } else if (pointer) {
            drawCursor(true);
        }
        if (pointer) {
            x = px;
            y = py;
            cw = pointer->w;
            ch = pointer->h;
            for (unsigned j = 0; j < ch; ++j)
                __builtin_memcpy(cursor + j * cw * 4, pointer->bytes + j * pointer->stride, cw * 4);
        }
        drawCursor(false);
    }
};
